// test_kmd_video.c：视频的运行时电源与两核分派（video_rtpm.c、vdec.c 的分派与队列、qai.c 的节点表与组件表，
//   与驱动其余源文件整份链接）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：TST-HOST-KMD
//
// 主机上没有视频单元：文件级装置（VidRigUp）直接搭出"两个解码核在运行、VideoRtpm = 2"的适配器（在途计数清零 →
//   RkgVidRtpmInit → 置单元使能与"在运行" → RkgVidNodesSet → 建组件表），供既有用例使用；按需上电的用例另用
//   VidRigOnDemand 摆出 StartDevice 的现行起点：F1、一个单元都不上电（RkgVidSwitchesRead → RkgVidNodesSet →
//   RkgVidRtpmOnDemandArm），第一笔上下文或作业到达时按单元的 ChainUp 上电，失败只隔离该单元。单元的上电链换成直接置
//   "在运行"，引擎 0 的超时定时器与复位工作项由 RkgVidRstInit 建立。kshim 不运行 DriverEntry，装置搭建之前用文件级的
//   驱动对象替它登记，拆卸时还原。注册表读不到，组件表按 VideoRtpm = 2 用 RkgVidNodesSet 同一个纯函数重建。节点进 F1
//   的状态照 RkgVidRtpmNodeDown 的结果摆：两个单元不在运行、两个引擎 RtpmOff = 1、组件 Cur = F1。上下文与提交走真实
//   的 DDI（CreateProcess、CreateDevice、CreateContext、SubmitCommandVirtual）。
#include "kmd_test.h"
#include "video.h"
#include "hwq.h"
#include "dispout.h"      // RKG_DISP / RKG_DISP_GAMMA_DIAG：0xE03 追加块与 VOP2 可读判定
#include "rk3588gpu.h"    // RkgDriverObject / RkgSetDriverObject：DriverEntry 登记的本驱动对象（工作项的 IoObject）
#include <stdio.h>
#include <string.h>

// 预留区：同 test_kmd_mem.c，开发板实测起点 0x200000（docs/kmd/memory/page-tables/design.md）
#define BOARD_RESV_START 0x200000ull

static NTSTATUS APIENTRY FakeReserveGpuVa(IN_CONST_HANDLE hAdapter, INOUT_PDXGKARGCB_RESERVEGPUVIRTUALADDRESSRANGE Args)
{
  UNREFERENCED_PARAMETER(hAdapter);
  if (Args->SizeInBytes != RKG_RESV_SIZE || Args->AllowUserModeMapping != 0) return STATUS_INVALID_PARAMETER;
  Args->StartVirtualAddress = BOARD_RESV_START;
  return STATUS_SUCCESS;
}

#define VID_CTX_MAX 32u

// 测试自己造的驱动对象：替 DriverEntry 登记给显示模块，作两个工作项的 IoObject
static DRIVER_OBJECT g_VidDrv;

typedef struct {
  PGPU_DEVICE    Dev;
  HANDLE         hProcess;    // hKmdProcess
  HANDLE         hDevice;
  HANDLE         hCtx[VID_CTX_MAX];
  ULONG          Ctx;
  ULONG          Comp;        // 解码节点的组件序
  PDRIVER_OBJECT SavedDrv;    // 搭建之前登记的驱动对象：拆卸时还原
} VID_RIG;

// 装置里的工作项（视频运行时电源、引擎复位）以本驱动的驱动对象作 IoObject，生产代码由 DriverEntry 登记。kshim 不运行
//   DriverEntry，所以搭建之前用 Drv 替它登记（NULL = 不登记，走主机单测才走到的那一支），拆卸时还原为搭建之前的值。
static VOID VidRigUp(VID_RIG *R, PDRIVER_OBJECT Drv)
{
  RtlZeroMemory(R, sizeof *R);
  R->SavedDrv = RkgDriverObject();
  RkgSetDriverObject(Drv);
  PGPU_DEVICE Dev = KmdDevAdd();
  R->Dev = Dev;
  KmdIfaceInstall(Dev);
  Dev->Iface.DxgkCbReserveGpuVirtualAddressRange = FakeReserveGpuVa;

  RkgVidInflightReset(Dev);
  RkgVidRtpmInit(Dev);
  RkgVidRstInit(Dev, (ULONG)RKG_VID_ENGINE_VDEC0);   // 上电链为引擎 0 建超时定时器与复位工作项
  Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].Enable = 1;
  Dev->Vid.Unit[RKG_VID_UNIT_VDEC1].Enable = 1;
  RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDEC0, TRUE);
  RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDEC1, TRUE);
  RkgVidNodesSet(Dev);
  uint32_t rep = 0, disp = 0, inv = 0;
  uint32_t n = RkgRtpmCompBuildAll(RKG_VID_RTPM_MODE_DRIVER, RKG_RTPM_DISPLAY_OFF, &Dev->Vid.NodeTable, &rep, &disp, &inv, Dev->Vid.Rtpm.Comp);
  RkgGpuRtpmCompMerge(Dev->GpuRtpm.Mode, &n, &rep, Dev->Vid.Rtpm.Comp);
  Dev->Vid.Rtpm.Mode = RKG_VID_RTPM_MODE_DRIVER;
  Dev->Vid.Rtpm.Count = n;
  Dev->Vid.Rtpm.Reported = rep;
  R->Comp = MAXULONG;
  for (ULONG k = 0; k < n; k++) {
    if (Dev->Vid.Rtpm.Comp[k].Node == RKG_VID_NODE_DECODE) R->Comp = k;
  }
  ULONG eng1 = (ULONG)RkgVidJobEngineOfNode(RkgVidNodeTableGet(Dev), RKG_VID_NODE_DECODE);
  KCHECK(RkgVidNodes(Dev) >= 1 && eng1 == RKG_VID_ENGINE_VDEC0 && R->Comp != MAXULONG,
    "node table with vdec0 and vdec1 running: %lu video node(s), node 1 master engine %lu (want vdec0 %u), "
    "VideoRtpm 2 components %lu, decode component %lu", RkgVidNodes(Dev), eng1, RKG_VID_ENGINE_VDEC0, n, R->Comp);

  DXGKARG_CREATEPROCESS cp;
  RtlZeroMemory(&cp, sizeof cp);
  cp.hDxgkProcess = (HANDLE)(ULONG_PTR)0x7000;
  NTSTATUS st = RkgDxgkCreateProcess(Dev, &cp);
  R->hProcess = cp.hKmdProcess;
  DXGKARG_CREATEDEVICE cd;
  RtlZeroMemory(&cd, sizeof cd);
  cd.hKmdProcess = R->hProcess;
  NTSTATUS st2 = NT_SUCCESS(st) ? RkgDxgkCreateDevice(Dev, &cd) : st;
  R->hDevice = cd.hDevice;
  KCHECK(NT_SUCCESS(st) && NT_SUCCESS(st2) && R->hDevice != NULL, "CreateProcess 0x%08lx (hKmdProcess %p), CreateDevice 0x%08lx (hDevice %p)",
    st, R->hProcess, st2, R->hDevice);
}

// 解码上下文（节点 1，单元 1 = VDPU381）。节点与单元的对应同开发板日志 "I vdec: node 1 = VDPU381 (engine 0, unit 1)"
//   （docs/video/engine/multicore/testing.md 的验证记录）；magic 与版本是协议常量，Flags 取唯一定义的 0。
static HANDLE VidCtxCreate(VID_RIG *R)
{
  RKG_VID_CTX_PRIV priv;
  RtlZeroMemory(&priv, sizeof priv);
  priv.Magic = RKG_VID_CTX_PRIV_MAGIC;
  priv.Version = RKG_VID_CTX_PRIV_VERSION;
  priv.Unit = 1;
  DXGKARG_CREATECONTEXT cc;
  RtlZeroMemory(&cc, sizeof cc);
  cc.NodeOrdinal = RKG_VID_NODE_DECODE;
  cc.pPrivateDriverData = &priv;
  cc.PrivateDriverDataSize = sizeof priv;
  NTSTATUS st = RkgDxgkCreateContext(R->hDevice, &cc);
  if (!NT_SUCCESS(st) || cc.hContext == NULL) {
    KCHECK(FALSE, "CreateContext(node 1, unit 1) #%lu: status 0x%08lx, hContext %p", R->Ctx, st, cc.hContext);
    return NULL;
  }
  R->hCtx[R->Ctx++] = cc.hContext;
  return cc.hContext;
}

// 一次解码提交的取值：用例名、命令长度、写表头的格式号与条目、第一笔的栅栏号（之后每个上下文加 1）。
//   单元号固定为 1（节点 1 的 VDPU381），私有数据按 3088 字节的 RKG_VID_SUB_PRIV 传。
typedef struct {
  const char *Case;
  UINT DmaBytes;                     // DmaBufferSize
  USHORT Format;                     // RKG_VID_SUB_PRIV.Format
  USHORT Count;                      // 条目数；Ent 为它的条目（Count 为 0 时为 NULL）
  const RKG_VID_REG_ENTRY *Ent;
  UINT Fence0;
} VID_FRAME;

// 开发板实测的一帧：vdecprobe-x64.exe -pcm -h264 解 h264-main-b-1 的那一帧（作业 32，进程 0x2678，节点 1）。164 条
//   写表取自内核日志的逐笔行 "D vdec: job 32 step 9/174" 到 "step 172/174"（窗口偏移减 0x100 即寄存器号），与
//   test/core/test_vid_job.c 的 k_vidJob32Table 逐条相同（docs/video/engine/jobs/testing.md）。日志不带条目的标志位，
//   同那份表填 0：地址表里没标地址而值非 0 的条目，校验照样按地址核对（不在本进程的预留区 [0x200000, 0x10200000)、
//   小于 0xFFE00000）。格式号 1（H.264）与表里 0x024（reg009 的 dec_mode）的 1 一致；栅栏号 32 是开发板那一帧的，
//   其余三笔逐个加 1。命令长度与 DMA 缓冲地址不是日志里的读数（内核日志不写这两项）：长度取 vdecprobe 的写法，
//   命令缓冲按驱动报告的 DmaBufferSize 建 64 KiB（docs/video/testing/vdecprobe/design.md）；地址同设想值一组，单元不读。
static const RKG_VID_REG_ENTRY k_vidBoardJob32[] = {
  { 0x020u, 0u, 0x00000000u }, { 0x024u, 0u, 0x00000001u }, { 0x030u, 0u, 0x00000182u }, { 0x034u, 0u, 0x00048201u },
  { 0x038u, 0u, 0x00000000u }, { 0x03Cu, 0u, 0x00000000u }, { 0x040u, 0u, 0x00000190u }, { 0x044u, 0u, 0x00003FFFu },
  { 0x048u, 0u, 0x00000014u }, { 0x04Cu, 0u, 0x00000014u }, { 0x050u, 0u, 0x000012C0u }, { 0x054u, 0u, 0x00000006u },
  { 0x058u, 0u, 0x00000000u }, { 0x05Cu, 0u, 0x00000000u }, { 0x060u, 0u, 0x00000000u }, { 0x064u, 0u, 0x00000000u },
  { 0x068u, 0u, 0x800FFFEFu }, { 0x06Cu, 0u, 0x00000000u }, { 0x070u, 0u, 0x00000000u }, { 0x074u, 0u, 0x00000000u },
  { 0x078u, 0u, 0x00000000u }, { 0x07Cu, 0u, 0x00000000u }, { 0x080u, 0u, 0x00EFFFFFu }, { 0x100u, 0u, 0x00000000u },
  { 0x104u, 0u, 0x00000002u }, { 0x108u, 0u, 0x00000002u }, { 0x10Cu, 0u, 0x00000000u }, { 0x110u, 0u, 0x00000000u },
  { 0x114u, 0u, 0x00000000u }, { 0x118u, 0u, 0x00000000u }, { 0x11Cu, 0u, 0x00000000u }, { 0x120u, 0u, 0x00000000u },
  { 0x124u, 0u, 0x00000000u }, { 0x128u, 0u, 0x00000000u }, { 0x12Cu, 0u, 0x00000000u }, { 0x130u, 0u, 0x00000000u },
  { 0x134u, 0u, 0x00000000u }, { 0x138u, 0u, 0x00000000u }, { 0x13Cu, 0u, 0x00000000u }, { 0x140u, 0u, 0x00000000u },
  { 0x144u, 0u, 0x00000000u }, { 0x148u, 0u, 0x00000000u }, { 0x14Cu, 0u, 0x00000000u }, { 0x150u, 0u, 0x00000000u },
  { 0x154u, 0u, 0x00000000u }, { 0x158u, 0u, 0x00000000u }, { 0x15Cu, 0u, 0x00000000u }, { 0x160u, 0u, 0x00000000u },
  { 0x164u, 0u, 0x00000000u }, { 0x168u, 0u, 0x00000000u }, { 0x16Cu, 0u, 0x00000000u }, { 0x170u, 0u, 0x00000000u },
  { 0x174u, 0u, 0x00000000u }, { 0x178u, 0u, 0x00000000u }, { 0x17Cu, 0u, 0x00000000u }, { 0x180u, 0u, 0x00000000u },
  { 0x184u, 0u, 0x00000000u }, { 0x188u, 0u, 0x00000000u }, { 0x18Cu, 0u, 0x0000000Eu }, { 0x190u, 0u, 0x00000000u },
  { 0x194u, 0u, 0x00000000u }, { 0x198u, 0u, 0x00000000u }, { 0x19Cu, 0u, 0x00000000u }, { 0x1A0u, 0u, 0x00000000u },
  { 0x1A4u, 0u, 0x00000000u }, { 0x1A8u, 0u, 0x00000000u }, { 0x1ACu, 0u, 0x00000000u }, { 0x1B0u, 0u, 0x00000000u },
  { 0x1B4u, 0u, 0x00000000u }, { 0x1B8u, 0u, 0x00000000u }, { 0x1BCu, 0u, 0x00000000u }, { 0x1C0u, 0u, 0x00000000u },
  { 0x200u, 0u, 0x10503000u }, { 0x204u, 0u, 0x10503000u }, { 0x208u, 0u, 0x10244000u }, { 0x20Cu, 0u, 0x10260200u },
  { 0x210u, 0u, 0x10244000u }, { 0x214u, 0u, 0x10209B80u }, { 0x218u, 0u, 0x1020A300u }, { 0x21Cu, 0u, 0x1020C4C0u },
  { 0x220u, 0u, 0x1020A440u }, { 0x224u, 0u, 0x1020A800u }, { 0x228u, 0u, 0x1020C5C0u }, { 0x22Cu, 0u, 0x10208000u },
  { 0x230u, 0u, 0x1020AF80u }, { 0x234u, 0u, 0x1020B700u }, { 0x238u, 0u, 0x1020C8C0u }, { 0x23Cu, 0u, 0x00000000u },
  { 0x240u, 0u, 0x00000000u }, { 0x244u, 0u, 0x00000000u }, { 0x248u, 0u, 0x00000000u }, { 0x24Cu, 0u, 0x00000000u },
  { 0x250u, 0u, 0x00000000u }, { 0x254u, 0u, 0x00000000u }, { 0x258u, 0u, 0x00000000u }, { 0x25Cu, 0u, 0x00000000u },
  { 0x260u, 0u, 0x00000000u }, { 0x264u, 0u, 0x00000000u }, { 0x268u, 0u, 0x00000000u }, { 0x26Cu, 0u, 0x00000000u },
  { 0x270u, 0u, 0x00000000u }, { 0x274u, 0u, 0x00000000u }, { 0x278u, 0u, 0x00000000u }, { 0x27Cu, 0u, 0x00000000u },
  { 0x280u, 0u, 0x00000000u }, { 0x284u, 0u, 0x10201000u }, { 0x288u, 0u, 0x00000000u }, { 0x28Cu, 0u, 0x10205000u },
  { 0x290u, 0u, 0x10212000u }, { 0x294u, 0u, 0x10212000u }, { 0x298u, 0u, 0x10212000u }, { 0x29Cu, 0u, 0x10212000u },
  { 0x2A0u, 0u, 0x10212000u }, { 0x2A4u, 0u, 0x10212000u }, { 0x2A8u, 0u, 0x10212000u }, { 0x2ACu, 0u, 0x10212000u },
  { 0x2B0u, 0u, 0x10212000u }, { 0x2B4u, 0u, 0x10212000u }, { 0x2B8u, 0u, 0x10212000u }, { 0x2BCu, 0u, 0x10212000u },
  { 0x2C0u, 0u, 0x10212000u }, { 0x2C4u, 0u, 0x10212000u }, { 0x2C8u, 0u, 0x10212000u }, { 0x2CCu, 0u, 0x10212000u },
  { 0x2D0u, 0u, 0x10206000u }, { 0x2D4u, 0u, 0x1022E200u }, { 0x2D8u, 0u, 0x1022E200u }, { 0x2DCu, 0u, 0x1022E200u },
  { 0x2E0u, 0u, 0x1022E200u }, { 0x2E4u, 0u, 0x1022E200u }, { 0x2E8u, 0u, 0x1022E200u }, { 0x2ECu, 0u, 0x1022E200u },
  { 0x2F0u, 0u, 0x1022E200u }, { 0x2F4u, 0u, 0x1022E200u }, { 0x2F8u, 0u, 0x1022E200u }, { 0x2FCu, 0u, 0x1022E200u },
  { 0x300u, 0u, 0x1022E200u }, { 0x304u, 0u, 0x1022E200u }, { 0x308u, 0u, 0x1022E200u }, { 0x30Cu, 0u, 0x1022E200u },
  { 0x310u, 0u, 0x1022E200u }, { 0x314u, 0u, 0x10200000u }, { 0x320u, 0u, 0x00000000u }, { 0x324u, 0u, 0x00000000u },
  { 0x328u, 0u, 0x00000000u }, { 0x32Cu, 0u, 0x00000000u }, { 0x330u, 0u, 0x00000000u }, { 0x400u, 0u, 0x0000000Bu },
  { 0x404u, 0u, 0x00000001u }, { 0x408u, 0u, 0x00000000u }, { 0x40Cu, 0u, 0x00000000u }, { 0x410u, 0u, 0x00000000u },
  { 0x414u, 0u, 0x00000000u }, { 0x418u, 0u, 0x00000000u }, { 0x420u, 0u, 0x00000000u }, { 0x434u, 0u, 0x00000000u },
  { 0x438u, 0u, 0x311100FFu }, { 0x43Cu, 0u, 0x00000000u }, { 0x440u, 0u, 0x00000000u }, { 0x444u, 0u, 0x00000000u },
  { 0x448u, 0u, 0x00000000u }, { 0x44Cu, 0u, 0x00000000u }, { 0x450u, 0u, 0x00000000u }, { 0x454u, 0u, 0x00000000u },
};
static const VID_FRAME k_vidFrameBoard = { "vdec-f1-dispatch-board-frame", 65536u, RKG_VID_SUB_FMT_H264,
  (USHORT)(sizeof k_vidBoardJob32 / sizeof k_vidBoardJob32[0]), k_vidBoardJob32, 32u };

// 设想值一组：命令长度仍按设想值取 4 KiB、栅栏号 1～4，写表用开发板实测的同一份整表（164 条）。被测的分派（vidMcSubmit）
//   只按上下文的绑定、两个引擎的队列深度与可用性选引擎，在读写表之前完成；写表按选中的单元核对，整表通过校验，作业
//   照常入队。空写表（0 条目、命令长度非 0）按原因码 4 拒绝，不能再作提交取值
static const VID_FRAME k_vidFrameAssumed = { "vdec-f1-dispatch-both-cores", 4096u, RKG_VID_SUB_FMT_H264,
  (USHORT)(sizeof k_vidBoardJob32 / sizeof k_vidBoardJob32[0]), k_vidBoardJob32, 1u };

// 分页执行路径的影子页表钩子（实现在 vmmu.c，原型按 paging.c 的约定写在该调用点：render.h 只放字段，这里再声明一次给
//   本文件用，形参与 paging.c 的逐字相同）
_IRQL_requires_(PASSIVE_LEVEL)
VOID RkgVidShadHook(_In_ PGPU_DEVICE Dev, _In_opt_ PRKG_PROCESS P, _In_ UINT32 Op, _In_ ULONG64 FirstVa, _In_ UINT32 Count,
                    _In_ UINT32 Level, _In_opt_ const volatile ULONG64 *Tab, _In_ UINT32 StartIndex,
                    _In_opt_ const VOID *Src, _In_opt_ const VOID *Dst);

// 把这一帧写表里的地址条目按一条页一条的叶级记录映射进本进程的影子页表。影子只比"这一页在不在"，不看指向哪一页，
//   描述符取一个假物理页。生产里做同一件事的是分页执行路径：页表更新在提交之前执行，作业提交时影子里已经有这些页
static VOID
VidShadMapFrame(VID_RIG *R, const VID_FRAME *F)
{
  const RKG_VID_VALID_UNIT *U = RkgVidValidUnitOf(RKG_VID_SUB_UNIT_VDPU381);
  PRKG_PROCESS              P = RkgProcessFromHandle(R->hProcess);
  uint64_t                  Leaf[RKG_VID_SHAD_GPU_ENTRIES];
  uint32_t                  I;

  if ((U == NULL) || (P == NULL) || (F->Ent == NULL)) {
    return;
  }
  for (I = 0u; I < F->Count; I++) {
    ULONG64  Va = (ULONG64)F->Ent[I].Value;
    uint32_t Idx;

    if ((U->Address((uint32_t)F->Format, (uint32_t)F->Ent[I].Reg) == 0u) || (Va == 0ull)) {
      continue;                                  // 不是地址寄存器，或这一路缓冲不用
    }
    Idx = (uint32_t)((Va >> RKG_VID_SHAD_PAGE_SHIFT) & (RKG_VID_SHAD_GPU_ENTRIES - 1u));
    RtlZeroMemory(Leaf, sizeof Leaf);
    Leaf[Idx] = 0x1A000000ull | RKG_VID_SHAD_DESC_TYPE;
    RkgVidShadHook(R->Dev, P, RKG_POP_UPDATE_PAGE_TABLE, Va, 1u, 0u, Leaf, Idx, NULL, NULL);
  }
}

// 提交一帧：写表头合格（单元 1、F 的格式号与条目），命令缓冲的内容单元不读。
//   提交之前先把这一帧的地址条目映射进本进程的影子页表（VidShadMapFrame）：生产里这些页由分页执行路径在提交之前映射
//   好，kshim 不跑分页记录，不映射的话提交入口会按"地址在影子里没有映射"当场判这一笔失败（vdec.c 的
//   RKG_VID_REJ_IOVA_MAP）。条目按单元的地址表选，写 0 的跳过，与校验第 7 步同一口径。
static NTSTATUS VidSubmit(VID_RIG *R, HANDLE hCtx, const VID_FRAME *F, UINT Fence)
{
  static RKG_VID_SUB_PRIV priv;
  PGPU_DEVICE Dev = R->Dev;

  VidShadMapFrame(R, F);
  RtlZeroMemory(&priv, sizeof priv);
  priv.Magic = RKG_VID_SUB_PRIV_MAGIC;
  priv.Version = RKG_VID_SUB_PRIV_VERSION;
  priv.Unit = RKG_VID_SUB_UNIT_VDPU381;
  priv.Format = F->Format;
  priv.Count = F->Count;
  if (F->Count != 0) RtlCopyMemory(priv.Entry, F->Ent, F->Count * sizeof priv.Entry[0]);
  DXGKARG_SUBMITCOMMANDVIRTUAL a;
  RtlZeroMemory(&a, sizeof a);
  a.hContext = hCtx;
  a.DmaBufferVirtualAddress = BOARD_RESV_START + RKG_RESV_SIZE;
  a.DmaBufferSize = F->DmaBytes;
  a.pDmaBufferPrivateData = &priv;
  a.DmaBufferPrivateDataSize = sizeof priv;
  a.DmaBufferUmdPrivateDataSize = sizeof priv;
  a.SubmissionFenceId = Fence;
  return RkgDxgkSubmitCommandVirtual(Dev, &a);
}

// 节点 1 进 F1：RkgVidRtpmNodeDown 成功之后的状态（两个单元的下电链置"不在运行"、两个引擎 RtpmOff = 1、组件 F1）
static VOID VidNodeToF1(VID_RIG *R)
{
  PGPU_DEVICE Dev = R->Dev;
  RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDEC1, FALSE);
  RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDEC0, FALSE);
  InterlockedExchange(&Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].RtpmOff, 1);
  InterlockedExchange(&Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1].RtpmOff, 1);
  Dev->Vid.Rtpm.Comp[R->Comp].Cur = RKG_VID_RTPM_F1;
}

static VOID VidRigDown(VID_RIG *R)
{
  PGPU_DEVICE Dev = R->Dev;
  // 停止设备的写法：先停运行时电源（置停止中、取消计时器），排着的工作项照常执行并因停止中直接返回，再停引擎 0 的
  //   定时器与复位工作项、清队列，最后释放运行时电源的工作项
  RkgVidRtpmSuspend(Dev);
  (VOID)kshim_work_run_all();
  RkgVidRstDone(Dev, (ULONG)RKG_VID_ENGINE_VDEC0);
  (VOID)RkgVidJobPurge(Dev, 0ull, TRUE, "test teardown");
  RkgVidRtpmFree(Dev);
  for (ULONG i = 0; i < R->Ctx; i++) (VOID)RkgDxgkDestroyContext(R->hCtx[i]);
  if (R->hDevice) (VOID)RkgDxgkDestroyDevice(R->hDevice);
  if (R->hProcess) (VOID)RkgDxgkDestroyProcess(Dev, R->hProcess);
  KmdDevRemove(Dev);
  RkgSetDriverObject(R->SavedDrv);
}

// ---- 1. F1 期间到达的上下文分到两个核 -----------------------------------------------------------------------------------
// 开发板（VideoRtpm = 2，两核解码）：节点从 F1 上电时 vdec0 的上电链先完成，vdec1 的还要 12～30 ms。缺陷：分派只把
// "在运行"的引擎算作可接作业，F1 期间与上电期间到达的上下文全部分到 vdec0，按在途数绑定在那里，一整轮作业 vdec1
// 收不到。测试在节点处于 F1 时建 4 个上下文、各提交一帧：作业只排队、不启动（单元不在运行），并请求节点上电；
// 要求两个核各分到一半（选引擎按队列深度，相等时选主引擎）。同一用例按两组提交取值各运行一次：设想值一组与开发板
// 实测的一帧（见 k_vidFrameAssumed、k_vidFrameBoard）。写表在分派之后按选中引擎的单元号校验：vdec0 与 vdec1 同为
// VDPU381，期望单元号都是 1，两组都要在两个核上通过校验。测试进程没有建视频的影子页目录，作业入队时另记一次
// "没有影子目录"的拒绝启动（VidRefused），F1 期间本来也不启动；分派与校验都在它之前，不受影响。
static VOID TestF1DispatchBothCores(const VID_FRAME *F)
{
  KmdCaseBegin(F->Case);
  VID_RIG R;
  VidRigUp(&R, &g_VidDrv);
  PGPU_DEVICE Dev = R.Dev;
  VidNodeToF1(&R);
  NTSTATUS st[4];
  ULONG mark = KmdLogMark();
  for (UINT i = 0; i < 4; i++) {
    HANDLE h = VidCtxCreate(&R);
    st[i] = h ? VidSubmit(&R, h, F, F->Fence0 + i) : STATUS_UNSUCCESSFUL;
  }
  LONG d0 = Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].VidQueueDepth;
  LONG d1 = Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1].VidQueueDepth;
  KCHECK(st[0] == STATUS_SUCCESS && st[1] == STATUS_SUCCESS && st[2] == STATUS_SUCCESS && st[3] == STATUS_SUCCESS,
    "4 contexts submit one frame each while node 1 is in F1: status 0x%08lx 0x%08lx 0x%08lx 0x%08lx", st[0], st[1], st[2], st[3]);
  KCHECK(d0 == 2 && d1 == 2,
    "queue depth after dispatch in F1: vdec0 %ld, vdec1 %ld (want 2 and 2: an engine powered off by runtime power still takes jobs)", d0, d1);
  KCHECK(Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].Running == FALSE && Dev->Vid.Unit[RKG_VID_UNIT_VDEC1].Running == FALSE &&
    kshim_work_pending() >= 1 && Dev->Vid.Rtpm.Comp[R.Comp].ArrivedInF1 == 4,
    "jobs only queue in F1: units running %u/%u, power-up work item queued (%lu pending), arrivals in F1 %lu (want 4)",
    (UINT)Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].Running, (UINT)Dev->Vid.Unit[RKG_VID_UNIT_VDEC1].Running, kshim_work_pending(),
    (ULONG)Dev->Vid.Rtpm.Comp[R.Comp].ArrivedInF1);
  const RKG_VID_JOB_ENG *e0 = &Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0];
  const RKG_VID_JOB_ENG *e1 = &Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1];
  LONG rej0 = 0, rej1 = 0;
  for (ULONG k = 0; k < RKG_VID_REJ_TOTAL; k++) {
    rej0 += e0->VidReject[k];
    rej1 += e1->VidReject[k];
  }
  KCHECK(e0->VidSubmitOk == 2 && e1->VidSubmitOk == 2 && rej0 == 0 && rej1 == 0 &&
    e0->VidEntryMax == (LONG)F->Count && e1->VidEntryMax == (LONG)F->Count,
    "write table (unit 1, format %u, %u entries, %u-byte command buffer) validated on the engine it was dispatched to: "
    "passed vdec0 %ld, vdec1 %ld (want 2 and 2), rejected vdec0 %ld, vdec1 %ld (want 0), entries vdec0 %ld, vdec1 %ld (want %u)",
    (UINT)F->Format, (UINT)F->Count, F->DmaBytes, e0->VidSubmitOk, e1->VidSubmitOk, rej0, rej1, e0->VidEntryMax, e1->VidEntryMax,
    (UINT)F->Count);
  UNREFERENCED_PARAMETER(mark);
  VidRigDown(&R);
  KmdCaseEnd();
}

// ---- 2. 视频的两个工作项绑定本驱动的驱动对象-----------------------------------------------------------------------------
// 工作项例程从系统拿到的第一个参数就是 IoInitializeWorkItem 的 IoObject：登记过的驱动对象时系统为它保持一份引用，本驱动
//   映像在例程返回之前不会被卸载；绑在 ACPI 的物理设备对象（Dev->Pdo）上时被引用的是总线驱动的对象。用例借驱动分配好的两个
//   工作项（视频运行时电源 Vid.RtpmWork、引擎复位的 Eng[0].VidRstWork）各排一次自己的例程，核对交来的是登记过的驱动对象。
//   之后不登记驱动对象重搭一次设备：两个工作项都不分配，各写一行 W；拆除之后 0 泄漏。
// 输入是设想值：用例核对的是工作项绑定哪个对象（指针相等），不涉及系统或硬件交来的结构。引擎取 vdec0 的引擎 0（开发板上
//   "vdec: node 1 = VDPU381 (engine 0, unit 1)"）。

typedef struct {
  PVOID Got;                                         // 例程收到的 IoObject
} VID_CAPTURE;

static VOID VidCaptureIoObject(PVOID IoObject, PVOID Context, PIO_WORKITEM IoWorkItem)
{
  UNREFERENCED_PARAMETER(IoWorkItem);
  ((VID_CAPTURE *)Context)->Got = IoObject;
}

static VOID TestWorkItemsDriverObject(VOID)
{
  KmdCaseBegin("vid-workitems-driver-object");
  VID_RIG R;
  VidRigUp(&R, &g_VidDrv);
  PGPU_DEVICE Dev = R.Dev;
  PIO_WORKITEM Rtpm = Dev->Vid.RtpmWork;
  PIO_WORKITEM Rst = Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].VidRstWork;
  KCHECK(Rtpm != NULL && Rst != NULL,
    "with a driver object registered: runtime power work item %p, engine 0 reset work item %p (want both non-NULL)",
    Rtpm, Rst);

  // 驱动此刻都没有排这两个工作项（Queued 为 0），用例借它们各排一次自己的例程，不影响驱动的状态
  VID_CAPTURE Cap;
  Cap.Got = NULL;
  IoQueueWorkItemEx(Rtpm, VidCaptureIoObject, DelayedWorkQueue, &Cap);
  BOOLEAN Ran = kshim_work_run(0);
  KCHECK(Ran && Cap.Got == (PVOID)&g_VidDrv && Cap.Got != (PVOID)Dev->Pdo,
    "the runtime power work item routine runs (%lu) and receives the registered driver object as IoObject: %p "
    "(want %p, the ACPI PDO is %p)", (ULONG)Ran, Cap.Got, (PVOID)&g_VidDrv, (PVOID)Dev->Pdo);
  Cap.Got = NULL;
  IoQueueWorkItemEx(Rst, VidCaptureIoObject, DelayedWorkQueue, &Cap);
  Ran = kshim_work_run(0);
  KCHECK(Ran && Cap.Got == (PVOID)&g_VidDrv && Cap.Got != (PVOID)Dev->Pdo,
    "the engine 0 reset work item routine runs (%lu) and receives the registered driver object as IoObject: %p "
    "(want %p, the ACPI PDO is %p)", (ULONG)Ran, Cap.Got, (PVOID)&g_VidDrv, (PVOID)Dev->Pdo);
  VidRigDown(&R);

  // 没有登记驱动对象（生产代码里 DriverEntry 无条件登记，只有主机单测走到这一支）：不分配工作项，各写一行 W
  ULONG mark = KmdLogMark();
  VidRigUp(&R, NULL);
  Dev = R.Dev;
  KCHECK(Dev->Vid.RtpmWork == NULL && Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].VidRstWork == NULL &&
    KmdLogFind(mark, "no driver object registered") != NULL,
    "without a registered driver object: runtime power work item %p, engine 0 reset work item %p (want both NULL), "
    "the line 'no driver object registered' is written", Dev->Vid.RtpmWork, Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].VidRstWork);
  VidRigDown(&R);
  KCHECK(kshim_mem_outstanding() == 0,
    "after the teardown without a driver object: %lu pool or page block(s) outstanding (want 0)", kshim_mem_outstanding());
  KmdCaseEnd();
}

// ---- 节点的下电：vdec0 本来不在运行、没有失效时算已进入目标状态 ---------------------------------------------------------
// 单元描述的契约（video.h 的 RKG_VID_UNIT_DESC）：ChainDown 返回 TRUE = 单元已进入目标状态，下电之后"没有标为失效且
//   已断电"。vdec0 的下电链在"视频在运行"为假时一笔寄存器都不写（只清引擎 0 的队列）并返回 FALSE，那是"这一次没有单元
//   可断电"，不是失败。用例把两个单元都置成不在运行（状态不是失效），持 CtlLock 调节点下电：两个引擎都置 RtpmOff、
//   组件进 F1、ToF1 加一、Fail 不变、日志里没有失败行；诊断出参与组件表同源。
static VOID TestNodeDownUnitNotRunning(VOID)
{
  KmdCaseBegin("rtpm node down while vdec0 is not running");
  VID_RIG R;
  VidRigUp(&R, &g_VidDrv);
  PGPU_DEVICE Dev = R.Dev;
  RKG_VID_RTPM_COMP *C = &Dev->Vid.Rtpm.Comp[R.Comp];
  RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDEC0, FALSE);
  RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDEC1, FALSE);
  uint32_t tof1 = C->ToF1;
  uint32_t fail = C->Fail;
  ULONG mark = KmdLogMark();
  RkgLockAcquire(&Dev->CtlLock);
  BOOLEAN ok = RkgVidRtpmNodeDown(Dev, R.Comp);
  RkgLockRelease(&Dev->CtlLock);
  LONG off0 = Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].RtpmOff;
  LONG off1 = Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1].RtpmOff;
  KCHECK(ok == TRUE, "node down with both units already off: RkgVidRtpmNodeDown returned %u (want TRUE %u: a unit that is "
    "not running and not broken is in the target state)", (UINT)ok, (UINT)TRUE);
  KCHECK(off0 == 1 && off1 == 1, "engines powered off after the node went to F1: vdec0 %ld, vdec1 %ld (want 1 and 1)",
    off0, off1);
  KCHECK(C->Cur == RKG_VID_RTPM_F1 && C->ToF1 == tof1 + 1 && C->Fail == fail,
    "component %lu after the switch: F state %u (want F1 %u), ToF1 %u (want %u), Fail %u (want %u)",
    R.Comp, C->Cur, RKG_VID_RTPM_F1, C->ToF1, tof1 + 1, C->Fail, fail);
  const char *bad = KmdLogFind(mark, "could not be powered off");
  KCHECK(bad == NULL, "no engine reported as not powered off: %s", bad ? bad : "(none)");
  RKG_VID_RTPM_SNAP snap;
  RkgVidRtpmStateFill(Dev, &snap);
  KCHECK(snap.Seg[R.Comp].FState == RKG_VID_RTPM_F1 && snap.Seg[R.Comp].ToF1 == C->ToF1,
    "diagnostic segment %lu: F state %u (want F1 %u), ToF1 %u (want %u: the same values as the component table)",
    R.Comp, snap.Seg[R.Comp].FState, RKG_VID_RTPM_F1, snap.Seg[R.Comp].ToF1, C->ToF1);
  VidRigDown(&R);
  KmdCaseEnd();
}

// ---- 同上一例，但 vdec0 标为失效：这一次下电真是失败 ---------------------------------------------------------------------
// 单元标为失效之后不会再有成功的下电或复位，直到设备重新启动：节点下电要按失败处理——vdec0 的引擎不置 RtpmOff、计一次
//   Fail、写一行 W（引擎与单元）。vdec1 照常关。
static VOID TestNodeDownVdec0Broken(VOID)
{
  KmdCaseBegin("rtpm node down while vdec0 is broken");
  VID_RIG R;
  VidRigUp(&R, &g_VidDrv);
  PGPU_DEVICE Dev = R.Dev;
  RKG_VID_RTPM_COMP *C = &Dev->Vid.Rtpm.Comp[R.Comp];
  RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDEC0, FALSE);
  RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDEC1, FALSE);
  Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].State = RKG_VID_ST_BROKEN;
  uint32_t fail = C->Fail;
  ULONG mark = KmdLogMark();
  RkgLockAcquire(&Dev->CtlLock);
  BOOLEAN ok = RkgVidRtpmNodeDown(Dev, R.Comp);
  RkgLockRelease(&Dev->CtlLock);
  LONG off0 = Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].RtpmOff;
  LONG off1 = Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1].RtpmOff;
  KCHECK(ok == FALSE, "node down with vdec0 broken: RkgVidRtpmNodeDown returned %u (want FALSE %u)", (UINT)ok, (UINT)FALSE);
  KCHECK(off0 == 0 && off1 == 1,
    "engines powered off after the switch: vdec0 %ld (want 0: its unit failed), vdec1 %ld (want 1)", off0, off1);
  KCHECK(C->Fail == fail + 1, "component %lu counted the failed unit: Fail %u (want %u)", R.Comp, C->Fail, fail + 1);
  const char *line = KmdLogFind(mark, "could not be powered off");
  KCHECK(line != NULL, "one line names the engine and the unit that could not be powered off: %s", line ? line : "(none)");
  VidRigDown(&R);
  KmdCaseEnd();
}

// ---- DPC 与任意 IRQL 的读者 ---------------------------------------------------------------------------------------------
// 空闲边沿在 DPC 里运行、忙判定可在任意 IRQL 调用：两者都在不持锁下读状态，kshim 核对 IRQL、持锁数与临界区层数
//   不变。按需上电下"组件在 F1、RtpmOff 为 1、所有单元未运行"时，空闲边沿看到 F1 不布置计时器、不排工作项，忙判定回 0
//   放行按需探测；只有正在切换（RtpmSwitching，Kind=1）、引擎被扣（RtpmHold，Kind=3）或任一单元仍在运行（Kind=2）
//   时忙判定才回 1 拒绝探测。
static ULONG g_VidBusyComp;
static ULONG g_VidBusyNode;
static ULONG g_VidBusyEng;
static ULONG g_VidBusyKind;
static ULONG g_VidBusyRet;

static VOID VidIdleEdgeAtDispatch(PVOID Ctx)
{
  RkgVidRtpmIdleEdge((PGPU_DEVICE)Ctx, RKG_VID_NODE_DECODE);
}

static VOID VidBusyDetailAtDispatch(PVOID Ctx)
{
  g_VidBusyRet = RkgVidRtpmBusyDetail((PGPU_DEVICE)Ctx, &g_VidBusyComp, &g_VidBusyNode, &g_VidBusyEng, &g_VidBusyKind);
}

static VOID TestRtpmReadersAtDispatch(VOID)
{
  KmdCaseBegin("rtpm idle edge and busy detail at dispatch level");
  VID_RIG R;
  VidRigUp(&R, &g_VidDrv);
  PGPU_DEVICE Dev = R.Dev;
  Dev->Vid.Rtpm.Comp[R.Comp].Cur = RKG_VID_RTPM_F1;
  InterlockedExchange(&Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].RtpmOff, 1);
  InterlockedExchange(&Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1].RtpmOff, 1);
  RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDEC0, FALSE);
  RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDEC1, FALSE);
  g_VidBusyComp = g_VidBusyNode = g_VidBusyEng = g_VidBusyKind = 0;
  g_VidBusyRet = 99;
  ULONG pending = kshim_work_pending();
  kshim_run_at_irql(DISPATCH_LEVEL, VidIdleEdgeAtDispatch, Dev);
  kshim_run_at_irql(DISPATCH_LEVEL, VidBusyDetailAtDispatch, Dev);
  KCHECK(g_VidBusyRet == 0 && g_VidBusyKind == 0,
    "busy detail at dispatch level allows F1 idle with no running unit: return %lu (want 0), kind %lu (want 0)",
    g_VidBusyRet, g_VidBusyKind);
  KCHECK(kshim_work_pending() == pending,
    "the idle edge saw F1 and left everything alone: %lu work item(s) pending (want %lu)", kshim_work_pending(), pending);

  // 正在切换（RtpmSwitching）：Kind = 1
  InterlockedExchange(&Dev->Vid.RtpmSwitchComp, (LONG)R.Comp);
  InterlockedExchange(&Dev->Vid.RtpmSwitching, 1);
  kshim_run_at_irql(DISPATCH_LEVEL, VidBusyDetailAtDispatch, Dev);
  KCHECK(g_VidBusyRet == 1 && g_VidBusyComp == R.Comp && g_VidBusyNode == RKG_VID_NODE_DECODE && g_VidBusyKind == 1,
    "busy detail during switching: return %lu (want 1), comp %lu (want %lu), node %lu (want %lu), kind %lu (want 1)",
    g_VidBusyRet, g_VidBusyComp, R.Comp, g_VidBusyNode, (ULONG)RKG_VID_NODE_DECODE, g_VidBusyKind);
  InterlockedExchange(&Dev->Vid.RtpmSwitching, 0);
  InterlockedExchange(&Dev->Vid.RtpmSwitchComp, -1);

  // 引擎被 RtpmHold 扣着：Kind = 3
  InterlockedExchange(&Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].RtpmHold, 1);
  kshim_run_at_irql(DISPATCH_LEVEL, VidBusyDetailAtDispatch, Dev);
  KCHECK(g_VidBusyRet == 1 && g_VidBusyEng == RKG_VID_ENGINE_VDEC0 && g_VidBusyNode == RKG_VID_NODE_DECODE &&
    g_VidBusyKind == 3,
    "busy detail on RtpmHold: return %lu (want 1), eng %lu (want 0), node %lu (want %lu), kind %lu (want 3)",
    g_VidBusyRet, g_VidBusyEng, g_VidBusyNode, (ULONG)RKG_VID_NODE_DECODE, g_VidBusyKind);
  InterlockedExchange(&Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].RtpmHold, 0);

  // 任一视频单元仍在运行：Kind = 2
  RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDEC0, TRUE);
  kshim_run_at_irql(DISPATCH_LEVEL, VidBusyDetailAtDispatch, Dev);
  KCHECK(g_VidBusyRet == 1 && g_VidBusyEng == RKG_VID_ENGINE_VDEC0 && g_VidBusyNode == RKG_VID_NODE_DECODE &&
    g_VidBusyKind == 2,
    "busy detail on running unit: return %lu (want 1), eng %lu (want 0), node %lu (want %lu), kind %lu (want 2)",
    g_VidBusyRet, g_VidBusyEng, g_VidBusyNode, (ULONG)RKG_VID_NODE_DECODE, g_VidBusyKind);
  RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDEC0, FALSE);
  VidRigDown(&R);
  KmdCaseEnd();
}

// ---- 启动设备复用上一次留下的工作项 -------------------------------------------------------------------------------------
// 停止一侧等满 1 s 仍不见"已排队"归 0 时保留工作项（宁可多留一个对象，也不在可能仍在执行的例程上释放它）。下一次启动
//   设备复用它，**不清"已排队"**：那一项还在队列里或正在执行，清掉之后下一次排入会再排同一个工作项，内核丢掉第二次
//   排队（收尾时也不再按"收尾再排一次"处理）。用例按这一串动作：置"要打开"并排工作项（kshim 只记下、不执行）→ 停止
//   一侧等满上限返回 → 启动设备复用 → 再置"要打开"并排一次（只置"收尾再排一次"）→ 执行到队列为空。解码组件此时在
//   F0，工作项例程按"已在目标状态"判定，不访问 MMIO。
static VOID TestWorkItemReuse(VOID)
{
  KmdCaseBegin("rtpm work item reused across a start device");
  VID_RIG R;
  VidRigUp(&R, &g_VidDrv);
  PGPU_DEVICE Dev = R.Dev;
  RKG_VID_RTPM_COMP *C = &Dev->Vid.Rtpm.Comp[R.Comp];
  ULONG mark = KmdLogMark();
  ULONG pending = kshim_work_pending();
  KCHECK(C->Cur == RKG_VID_RTPM_F0, "decode component %lu starts in F state %u (want F0 %u)", R.Comp, C->Cur,
    RKG_VID_RTPM_F0);
  InterlockedExchange(&Dev->Vid.RtpmWantUp[R.Comp], 1);
  RkgVidRtpmKick(Dev);
  KCHECK(kshim_work_pending() == pending + 1 && Dev->Vid.RtpmQueued == 1,
    "the first request queues the work item: %lu pending (want %lu), RtpmQueued %ld (want 1)",
    kshim_work_pending(), pending + 1, Dev->Vid.RtpmQueued);
  RkgVidRtpmSuspend(Dev);                            // 等满上限返回：工作项仍留在队列里
  KCHECK(Dev->Vid.RtpmQueued == 1 && Dev->Vid.RtpmStopping == 1,
    "stop device gives up on the queued work item after the limit: RtpmQueued %ld (want 1), RtpmStopping %ld (want 1)",
    Dev->Vid.RtpmQueued, Dev->Vid.RtpmStopping);
  RkgVidRtpmInit(Dev);                               // 下一次启动设备复用，不清"已排队"
  KCHECK(Dev->Vid.RtpmQueued == 1 && Dev->Vid.RtpmStopping == 0 && Dev->Vid.RtpmRequeue == 0,
    "start device reuses the work item and keeps it queued: RtpmQueued %ld (want 1), RtpmStopping %ld (want 0), "
    "RtpmRequeue %ld (want 0)", Dev->Vid.RtpmQueued, Dev->Vid.RtpmStopping, Dev->Vid.RtpmRequeue);
  const char *line = KmdLogFind(mark, "still queued; it is reused");
  KCHECK(line != NULL, "one line says the work item of the previous start is still queued: %s", line ? line : "(none)");
  InterlockedExchange(&Dev->Vid.RtpmWantUp[R.Comp], 1);
  RkgVidRtpmKick(Dev);                               // 只置"收尾再排一次"，不重复排同一个工作项
  KCHECK(kshim_work_pending() == pending + 1 && Dev->Vid.RtpmRequeue == 1,
    "the second request asks for one more run instead of queueing the work item again: %lu pending (want %lu), "
    "RtpmRequeue %ld (want 1)", kshim_work_pending(), pending + 1, Dev->Vid.RtpmRequeue);
  ULONG runs = kshim_work_run_all();
  KCHECK(runs == 2 && kshim_work_pending() == pending && Dev->Vid.RtpmQueued == 0,
    "both runs of the routine happen: %lu run(s) (want 2), %lu pending (want %lu), RtpmQueued %ld (want 0)",
    runs, kshim_work_pending(), pending, Dev->Vid.RtpmQueued);
  VidRigDown(&R);
  KmdCaseEnd();
}

// ---- 3. 按需上电：打开上下文与第一笔作业把节点带回 F0 -------------------------------------------------------------
// 启动设备与回到 D0 只读开关、一个单元都不上电（device.c 调 RkgVidSwitchesRead 与 RkgVidRtpmOnDemandArm）。
//   VidRigOnDemand 摆出这个起点：两个单元不在运行、两个引擎 RtpmOff = 1、组件 F1、每个单元没有结论。此后
//   * 打开上下文（ddi.c 的 RkgCreateVideoContext → RkgVidRtpmWantOnOpen）排一次上电，但不计提交数；
//   * 第一笔作业（vdec.c 的提交入口 → RkgVidRtpmWantOn）同样排一次，并计一次 ArrivedInF1；
//   * 工作项执行时按单元的 ChainUp 上电。本装置不装视频单元的窗口（窗口模型在 test_kmd_vidpwr.c），链在窗口判定
//     处拒绝，于是每个单元的结论是 not ready: power-on chain，排着的作业被清掉并按失败报完成。
// 输入取值：开发板的开机上电链（开发板实测读数，普查 2.1 节）
//   给出 vdec0 的 hwid 0x53813f05 与 214 ms 的上电链用时；本文件用到这两项读数，其余是设想值（窗口、页目录与队列
//   深度由装置或本模块的纯函数决定）。
static VOID VidRigOnDemand(VID_RIG *R)
{
  PGPU_DEVICE Dev = R->Dev;

  Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].Enable = 1u;
  Dev->Vid.Unit[RKG_VID_UNIT_VDEC1].Enable = 1u;
  RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDEC0, FALSE);
  RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDEC1, FALSE);
  RkgLockAcquire(&Dev->CtlLock);
  RkgVidRtpmOnDemandArm(Dev);
  RkgLockRelease(&Dev->CtlLock);
}

// 节点上电成功之后的状态（RkgVidRtpmNodeUp 第 2 段的结果）：两个引擎不被运行时电源关着、组件 F0；单元 0 的结论按
//   开发板实测写一行就绪（hwid 0x53813f05、上电链 214 ms）。本装置不装视频单元的窗口与 PMU，真的上电链跑不起来，因此
//   "在运行"保持为假、下电链对不在运行的单元直接成功（"没有单元可断电"不是失败）——这一组用例判的是组件与结论的状态机，
//   链与硬件由 test_kmd_vidpwr.c 的模型覆盖。
static VOID VidRigNodeUp(VID_RIG *R)
{
  PGPU_DEVICE Dev = R->Dev;

  InterlockedExchange(&Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].RtpmOff, 0);
  InterlockedExchange(&Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1].RtpmOff, 0);
  InterlockedExchange(&Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].RtpmHold, 0);
  InterlockedExchange(&Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1].RtpmHold, 0);
  Dev->Vid.Rtpm.Comp[R->Comp].Cur = RKG_VID_RTPM_F0;
  RkgVidUnitReadyLog(Dev, RKG_VID_UNIT_VDEC0, TRUE, 214u, 0x53813f05u, 0u, NULL, 0u, 0u, 0u);
}

static VOID TestOnDemandFirstUse(VOID)
{
  KmdCaseBegin("vidpwr on-demand first use");
  VID_RIG R;
  VidRigUp(&R, &g_VidDrv);
  PGPU_DEVICE Dev = R.Dev;
  RKG_VID_RTPM_COMP *C = &Dev->Vid.Rtpm.Comp[R.Comp];
  VidRigOnDemand(&R);
  RKG_VID_UNIT_READY *U0 = &Dev->Vid.Ready[RKG_VID_UNIT_VDEC0];
  RKG_VID_UNIT_READY *U1 = &Dev->Vid.Ready[RKG_VID_UNIT_VDEC1];
  KCHECK(C->Cur == RKG_VID_RTPM_F1 && Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].RtpmOff == 1 &&
    Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1].RtpmOff == 1 && U0->Have == 0 && U1->Have == 0,
    "start device leaves the decode node in F1 with no unit powered on: F state %u (want F1 %u), RtpmOff %ld/%ld "
    "(want 1/1), conclusions %ld/%ld (want 0/0)", C->Cur, RKG_VID_RTPM_F1,
    Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].RtpmOff, Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1].RtpmOff, U0->Have, U1->Have);

  ULONG pending = kshim_work_pending();
  HANDLE h = VidCtxCreate(&R);
  KCHECK(h != NULL && kshim_work_pending() == pending + 1 && Dev->Vid.RtpmWantUp[R.Comp] == 1 &&
    C->ArrivedInF1 == 0,
    "opening the first video context queues the power-up work item without counting a submission: hContext %p, "
    "%lu work item(s) pending (want %lu), want up %ld (want 1), arrivals in F1 %u (want 0)", h, kshim_work_pending(),
    pending + 1, Dev->Vid.RtpmWantUp[R.Comp], C->ArrivedInF1);

  ULONG runs = kshim_work_run_all();
  KCHECK(runs >= 1 && C->Cur == RKG_VID_RTPM_F0 && C->ToF0 == 0 && C->Fail == 2,
    "the work item runs the node up; both chains refuse without a window: %lu run(s), F state %u (want F0), ToF0 %u "
    "(want 0: not every unit came up), Fail %u (want 2: one per engine of the node)", runs, C->Cur, C->ToF0, C->Fail);
  KCHECK(U0->Have == 1 && U0->Ready == 0 && U0->Step == (LONG)RKG_VID_UNIT_STEP_PREREQ &&
    U1->Have == 1 && U1->Ready == 0,
    "one conclusion per unit of the node, both not ready at the prerequisite (no window): unit 0 have %ld ready %ld step %ld "
    "(want 1/0/%u), unit 1 have %ld ready %ld", U0->Have, U0->Ready, U0->Step, (UINT)RKG_VID_UNIT_STEP_CHAIN,
    U1->Have, U1->Ready);
  KCHECK(U0->Line[0] != 0, "the conclusion line of unit 0 is recorded for the read-back command: %s", U0->Line);

  // 再摆一次按需上电的起点，这一次用已有的上下文提交一帧：第一笔作业计一次 ArrivedInF1，作业留在队列里不启动
  VidRigOnDemand(&R);
  pending = kshim_work_pending();
  NTSTATUS st = VidSubmit(&R, h, &k_vidFrameBoard, k_vidFrameBoard.Fence0);
  LONG d0 = Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].VidQueueDepth;
  LONG d1 = Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1].VidQueueDepth;
  KCHECK(NT_SUCCESS(st) && C->ArrivedInF1 == 1 && Dev->Vid.RtpmWantUp[R.Comp] == 1 &&
    kshim_work_pending() == pending + 1 && (d0 + d1) == 1,
    "the first submission in F1 is queued and asks for the power-up: status 0x%08lx, arrivals in F1 %u (want 1), "
    "want up %ld (want 1), %lu work item(s) pending (want %lu), queue depth %ld + %ld (want 1)", st, C->ArrivedInF1,
    Dev->Vid.RtpmWantUp[R.Comp], kshim_work_pending(), pending + 1, d0, d1);
  VidRigDown(&R);
  KmdCaseEnd();
}

// ---- 4. 空闲下电：节点在 F0 且队列空时回到 F1，结论跟着说没有上电 -----------------------------------------------------
// 驱动自管的一档（VideoRtpm = 2）：RkgVidRtpmIdleStart 建每个视频组件的空闲计时器并布置一次，100 ms 到期由计时器的
//   DPC 置"要关闭"并排工作项，工作项按 RkgVidRtpmNodeDown 关掉节点。用例把虚拟时间推过 100 ms（RKG_VID_RTPM_IDLE_DUE）、
//   执行到期的 DPC 与工作项，核对下电之后的状态：两个单元不在运行、两个引擎 RtpmOff = 1、组件 F1、ToF1 加一；单元 0 的
//   结论留着"就绪"与用时，只把"现在上电"清掉——判据读得到上次的结论，也读得到此刻没上电。
static VOID TestOnDemandIdleDown(VOID)
{
  KmdCaseBegin("vidpwr on-demand idle power-down");
  VID_RIG R;
  VidRigUp(&R, &g_VidDrv);
  PGPU_DEVICE Dev = R.Dev;
  RKG_VID_RTPM_COMP *C = &Dev->Vid.Rtpm.Comp[R.Comp];
  VidRigOnDemand(&R);
  VidRigNodeUp(&R);
  RKG_VID_UNIT_READY *U0 = &Dev->Vid.Ready[RKG_VID_UNIT_VDEC0];
  char line[sizeof(U0->Line)];
  RtlStringCchCopyA(line, ARRAYSIZE(line), U0->Line);
  uint32_t tof1 = C->ToF1;
  RkgLockAcquire(&Dev->CtlLock);
  RkgVidRtpmIdleStart(Dev);                            // 建空闲计时器，为每个视频组件布置一次
  RkgLockRelease(&Dev->CtlLock);
  kshim_clock_advance_us((ULONG64)RKG_VID_RTPM_IDLE_MS * 1000ull + 50000ull);   // 推过 100 ms 的空闲到期
  ULONG dpcsLeft = kshim_dpc_run_all();                     // 计时器到期时 DPC 多半已在推进虚拟时间时跑过
  ULONG runs = kshim_work_run_all();
  KCHECK(runs >= 1 && C->Cur == RKG_VID_RTPM_F1 && C->ToF1 == tof1 + 1 &&
    Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].RtpmOff == 1 && Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1].RtpmOff == 1,
    "the idle timer brings the node back to F1: %lu run(s) (%lu dpc(s) left), F state %u (want F1 %u), ToF1 %u "
    "(want %u), RtpmOff %ld/%ld (want 1/1)", runs, dpcsLeft, C->Cur, RKG_VID_RTPM_F1, C->ToF1, tof1 + 1,
    Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].RtpmOff, Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1].RtpmOff);
  KCHECK(Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].Running == FALSE && Dev->Vid.Unit[RKG_VID_UNIT_VDEC1].Running == FALSE,
    "both units are off after the idle switch: vdec0 running %u, vdec1 running %u (want 0 and 0)",
    (UINT)Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].Running, (UINT)Dev->Vid.Unit[RKG_VID_UNIT_VDEC1].Running);
  KCHECK(U0->Have == 1 && U0->Ready == 1 && U0->Powered == 0 && U0->ElapsedMs == 214 &&
    strcmp(U0->Line, line) == 0,
    "the conclusion keeps ready and the elapsed time and now says not powered: have %ld ready %ld powered %ld "
    "(want 1/1/0), elapsed %ld ms (want 214), line unchanged %u", U0->Have, U0->Ready, U0->Powered, U0->ElapsedMs,
    (UINT)(strcmp(U0->Line, line) == 0));
  VidRigDown(&R);
  KmdCaseEnd();
}

// ---- 5. 上电与停设备交错：停止一侧先到，工作项不动硬件 ---------------------------------------------------------------
// 停止设备在取 CtlLock 之前调 RkgVidRtpmSuspend（置"停止中"、取消计时器、等排着的工作项）。上电请求已经排进队列时，
//   工作项随后执行：判定回"设备正在停止"，一笔寄存器都不写、组件留在 F1、单元仍不在运行、结论仍未写成就绪。作业留着，
//   随停止设备的清队列结束。
static VOID TestOnDemandStopDuringUp(VOID)
{
  KmdCaseBegin("vidpwr on-demand stop device while powering up");
  VID_RIG R;
  VidRigUp(&R, &g_VidDrv);
  PGPU_DEVICE Dev = R.Dev;
  RKG_VID_RTPM_COMP *C = &Dev->Vid.Rtpm.Comp[R.Comp];
  VidRigOnDemand(&R);
  HANDLE h = VidCtxCreate(&R);
  KCHECK(h != NULL && kshim_work_pending() >= 1 && C->ArrivedInF1 == 0,
    "a power-up request is queued before the device is stopped: hContext %p, %lu work item(s) pending, "
    "arrivals in F1 %u (want 0)", h, kshim_work_pending(), C->ArrivedInF1);
  RkgVidRtpmSuspend(Dev);
  ULONG runs = kshim_work_run_all();
  KCHECK(runs >= 1 && C->Cur == RKG_VID_RTPM_F1 && Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].Running == FALSE &&
    Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].RtpmOff == 1 && Dev->Vid.Ready[RKG_VID_UNIT_VDEC0].Have == 0,
    "the work item leaves the hardware alone while the device is stopping: %lu run(s), F state %u (want F1), "
    "vdec0 running %u (want 0), RtpmOff %ld (want 1), conclusion %ld (want 0)", runs, C->Cur,
    (UINT)Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].Running, Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].RtpmOff,
    Dev->Vid.Ready[RKG_VID_UNIT_VDEC0].Have);
  KCHECK(C->ToF0 == 0 && C->Fail == 0,
    "no switch was counted as an attempt: ToF0 %u (want 0), Fail %u (want 0)", C->ToF0, C->Fail);
  VidRigDown(&R);
  KmdCaseEnd();
}

// ---- 6. 上电与超时恢复交错：整卡复位期间推迟，复位之后再做 -----------------------------------------------------------
// 整卡复位（Eng->Tdr.Active）期间工作项的判定回"推迟"：请求留着、不动硬件；RkgVidTdrRestart 末尾的 RkgVidRtpmKick 再排
//   一次，那时才真的上电。用例先置 Tdr.Active 跑一次（组件仍在 F1、ToF0 与 Fail 都没动、请求还在），再清掉并 Kick 跑
//   第二次。
static VOID TestOnDemandResetDuringUp(VOID)
{
  KmdCaseBegin("vidpwr on-demand adapter reset while powering up");
  VID_RIG R;
  VidRigUp(&R, &g_VidDrv);
  PGPU_DEVICE Dev = R.Dev;
  RKG_VID_RTPM_COMP *C = &Dev->Vid.Rtpm.Comp[R.Comp];
  VidRigOnDemand(&R);
  HANDLE h = VidCtxCreate(&R);
  InterlockedExchange(&Dev->Eng->Tdr.Active, 1);       // 整卡复位进行中
  ULONG runs = kshim_work_run_all();
  KCHECK(h != NULL && runs >= 1 && C->Cur == RKG_VID_RTPM_F1 && C->ToF0 == 0 && C->Fail == 0 &&
    Dev->Vid.RtpmWantUp[R.Comp] == 1 && Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].Running == FALSE,
    "the request is deferred while the adapter is being reset: %lu run(s), F state %u (want F1), ToF0 %u "
    "(want 0), Fail %u (want 0), want up %ld (want 1 kept), vdec0 running %u (want 0)", runs, C->Cur, C->ToF0,
    C->Fail, Dev->Vid.RtpmWantUp[R.Comp], (UINT)Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].Running);
  InterlockedExchange(&Dev->Eng->Tdr.Active, 0);       // 复位结束：RkgVidTdrRestart 末尾会 Kick
  RkgVidRtpmKick(Dev);
  runs = kshim_work_run_all();
  KCHECK(runs >= 1 && C->Fail >= 1 && Dev->Vid.Ready[RKG_VID_UNIT_VDEC0].Have == 1,
    "after the reset the deferred request runs the node up: %lu run(s), Fail %u (want at least 1: the chain refused "
    "without a window), conclusion of unit 0 %ld (want 1)", runs, C->Fail,
    Dev->Vid.Ready[RKG_VID_UNIT_VDEC0].Have);
  VidRigDown(&R);
  KmdCaseEnd();
}

// ---- 7. Escape 0xE08 VIDEO_STATE.Running：按需未上电/已上电/空闲下电/开关关/单元失效/无节点 ---------------------------
// 用户态能力查询要求 0xE08 的 VideoEnable == 1 && Running == 1 才报解码 profile。Running 报"vdec0 能否接作业"
//   （开关开、未失效、节点表有 vdec0 节点），按需上电下未上电或空闲下电后仍为 1；真实的上电状态由 0xE11 读。
static NTSTATUS VidCallVideoState(PGPU_DEVICE Dev, rkgpu_video_state *Out)
{
  static UCHAR     Buf[RKGPU_ESC_ARGS_OFFSET + sizeof(rkgpu_video_state)];
  rkgpu_esc_hdr   *Hdr = (rkgpu_esc_hdr *)Buf;
  DXGKARG_ESCAPE   Esc;
  NTSTATUS         St;

  RtlZeroMemory(Buf, sizeof Buf);
  Hdr->magic = RKGPU_ESC_MAGIC;
  Hdr->abi = RKGPU_WDDM_ABI_VERSION;
  Hdr->total_size = (uint32_t)sizeof Buf;
  Hdr->code = RKGPU_ESC_VIDEO_STATE;
  Hdr->args_size = 0u;
  RtlZeroMemory(&Esc, sizeof Esc);
  Esc.pPrivateDriverData = Buf;
  Esc.PrivateDriverDataSize = (UINT)sizeof Buf;
  St = RkgDxgkEscape(Dev, &Esc);
  if (NT_SUCCESS(St) && Out != NULL) {
    RtlCopyMemory(Out, Buf + RKGPU_ESC_ARGS_OFFSET, sizeof *Out);
  }
  return NT_SUCCESS(St) ? (NTSTATUS)Hdr->status : St;
}

static NTSTATUS VidCallVideoUnits(PGPU_DEVICE Dev, rkgpu_video_units_out *Out)
{
  static UCHAR     Buf[RKGPU_ESC_ARGS_OFFSET + sizeof(rkgpu_video_units_out)];
  rkgpu_esc_hdr   *Hdr = (rkgpu_esc_hdr *)Buf;
  DXGKARG_ESCAPE   Esc;
  NTSTATUS         St;

  RtlZeroMemory(Buf, sizeof Buf);
  Hdr->magic = RKGPU_ESC_MAGIC;
  Hdr->abi = RKGPU_WDDM_ABI_VERSION;
  Hdr->total_size = (uint32_t)sizeof Buf;
  Hdr->code = RKGPU_ESC_VIDEO_UNITS;
  Hdr->args_size = 0u;
  RtlZeroMemory(&Esc, sizeof Esc);
  Esc.pPrivateDriverData = Buf;
  Esc.PrivateDriverDataSize = (UINT)sizeof Buf;
  St = RkgDxgkEscape(Dev, &Esc);
  if (NT_SUCCESS(St) && Out != NULL) {
    RtlCopyMemory(Out, Buf + RKGPU_ESC_ARGS_OFFSET, sizeof *Out);
  }
  return NT_SUCCESS(St) ? (NTSTATUS)Hdr->status : St;
}

static VOID TestVideoStateRunningOnDemand(VOID)
{
  KmdCaseBegin("video state Running semantics under on-demand power");
  VID_RIG R;
  VidRigUp(&R, &g_VidDrv);
  PGPU_DEVICE Dev = R.Dev;
  rkgpu_video_state Vs;
  rkgpu_video_units_out Vu;
  NTSTATUS St, StU;

  // 1) 按需未上电：vdec0 硬件未上电（RkgVidIsRunning == FALSE），但开关开、未失效、有节点 -> 0xE08 Running == 1，
  //    同时 0xE11 如实报 0 powered 与未上电
  VidRigOnDemand(&R);
  St = VidCallVideoState(Dev, &Vs);
  StU = VidCallVideoUnits(Dev, &Vu);
  KCHECK(NT_SUCCESS(St) && NT_SUCCESS(StU) && RkgVidIsRunning(Dev) == FALSE &&
    Vs.VideoEnable == 1u && Vs.Running == 1u && Vs.VdecNode == RKG_VID_NODE_DECODE &&
    Vu.powered == 0u && (Vu.Unit[RKG_VID_UNIT_VDEC0].flags & RKGPU_VIDEO_UNITS_FLAG_POWERED) == 0u,
    "on-demand unpowered: 0xE08 VideoEnable %u Running %u VdecNode %u (want 1/1/1), hw running %u (want 0), "
    "0xE11 powered %u flags 0x%x (want 0/unpowered)", Vs.VideoEnable, Vs.Running, Vs.VdecNode,
    (UINT)RkgVidIsRunning(Dev), Vu.powered, Vu.Unit[RKG_VID_UNIT_VDEC0].flags);

  // 2) 已上电：硬件上电运行中 -> 0xE08 Running == 1
  RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDEC0, TRUE);
  St = VidCallVideoState(Dev, &Vs);
  KCHECK(NT_SUCCESS(St) && RkgVidIsRunning(Dev) != FALSE && Vs.VideoEnable == 1u && Vs.Running == 1u,
    "powered on: 0xE08 VideoEnable %u Running %u (want 1/1), hw running %u (want 1)",
    Vs.VideoEnable, Vs.Running, (UINT)RkgVidIsRunning(Dev));

  // 3) 空闲下电后：硬件已断电回 F1 -> 0xE08 Running 仍为 1（后续能力查询照常报解码 profile）
  VidNodeToF1(&R);
  St = VidCallVideoState(Dev, &Vs);
  KCHECK(NT_SUCCESS(St) && RkgVidIsRunning(Dev) == FALSE && Vs.VideoEnable == 1u && Vs.Running == 1u,
    "after idle power-off: 0xE08 VideoEnable %u Running %u (want 1/1), hw running %u (want 0)",
    Vs.VideoEnable, Vs.Running, (UINT)RkgVidIsRunning(Dev));

  // 4) 开关关：VideoEnable == 0 -> 0xE08 Running == 0
  Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].Enable = 0u;
  St = VidCallVideoState(Dev, &Vs);
  KCHECK(NT_SUCCESS(St) && Vs.VideoEnable == 0u && Vs.Running == 0u,
    "switch off: 0xE08 VideoEnable %u Running %u (want 0/0)", Vs.VideoEnable, Vs.Running);

  // 5) 单元判失效：开关为 1 但 State == BROKEN -> 0xE08 Running == 0
  Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].Enable = 1u;
  Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].State = RKG_VID_ST_BROKEN;
  St = VidCallVideoState(Dev, &Vs);
  KCHECK(NT_SUCCESS(St) && Vs.VideoEnable == 1u && Vs.Running == 0u,
    "unit broken: 0xE08 VideoEnable %u Running %u (want 1/0)", Vs.VideoEnable, Vs.Running);

  // 6) 混合调度（HwSch=1）下不再抑制视频节点：重建节点表仍报 vdec0，0xE08 Running == 1；
  //    而节点表确实没有 vdec0（例如启动时开关为 0 未入表，之后再把开关改为 1 但表未重建）-> 0xE08 Running == 0
  Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].State = RKG_VID_ST_OK;
  Dev->Eng->HwSch = RKG_HWSCH_ON;
  Dev->Eng->HwSchActive = 1u;
  RkgVidNodesSet(Dev);
  St = VidCallVideoState(Dev, &Vs);
  KCHECK(NT_SUCCESS(St) && Vs.Nodes == 2u && Vs.VdecNode == RKG_VID_NODE_DECODE && Vs.Running == 1u,
    "HwSch on keeps vdec0 node: 0xE08 Nodes %u VdecNode %u Running %u (want 2/1/1)",
    Vs.Nodes, Vs.VdecNode, Vs.Running);
  Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].Enable = 0u;
  RkgVidNodesSet(Dev);
  Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].Enable = 1u;
  St = VidCallVideoState(Dev, &Vs);
  KCHECK(NT_SUCCESS(St) && Vs.Nodes == 1u && Vs.VdecNode == 0u && Vs.Running == 0u,
    "no vdec0 node in table: 0xE08 Nodes %u VdecNode %u Running %u (want 1/0/0)",
    Vs.Nodes, Vs.VdecNode, Vs.Running);
  Dev->Eng->HwSchActive = 0u;
  Dev->Eng->HwSch = RKG_HWSCH_OFF;

  VidRigDown(&R);
  KmdCaseEnd();
}

// ---- 8. 共用开关与核掩码（VideoJpegeCores / VideoRgaCores）驱动每核 Enable、节点建表与 0xE11 ------------------
// 复现开发板实测（VID-PLAT-PWR:on-demand 的 units-boot.txt）：14 个单元开关均未设（按缺省开）时，此前只填了
//   JPEGE0 与 RGA3_0 的 Enable，导致 VEPU121-1..3（单元 8～10）与 RGA3-1（单元 12）全部报 switch off、节点表只有
//   9 个节点（少了 VEPU121-1..3，且 RGA3 节点缺核 1）。修复后在 RkgVidSwitchesRead 里统一读共用开关与核掩码并逐核
//   填 Enable：
//   1. 缺省掩码（键未设）：VEPU121-0..3 与 RGA3-0..1 全部 Enable = 1，12 个节点（11 个视频节点），RGA3 节点含两核，
//      0xE11 中 VEPU121-1..3 与 RGA3-1 均带 ENABLE 标志（不再 switch off）；
//   2. 部分掩码（VideoJpegeCores = 0x5 选核 0、2；VideoRgaCores = 0x1 只选核 0）：仅选中核入表，未选中核带 switch off，
//      VEPU121-1/-3 记 I 级原因行，RGA3-1 不误报 broken W 行；
//   3. RGA3 只选核 1（VideoRgaCores = 0x2）：核 0 与核 1 的 Enable 均为 0（0xE11 与节点表口径一致，两核均带
//      switch off），不报 RGA3 节点，日志写 W 行说明主引擎未选而不是误报 marked broken；
//   4. 共用开关为 0（VideoJpege = 0、VideoRga = 0，即使掩码写了非法值 0x10 / 0）：不读核掩码、不写 video: jpege/rga
//      非法掩码 W 行，不写 vdec: VEPU121/RGA3 原因行，对应核全部 Enable = 0 且不入节点表。
static VOID TestCoreMaskSwitchesAndNodes(VOID)
{
  static const WCHAR SvcPathStr[] = L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\rk3588gpu";
  UNICODE_STRING SvcPath;
  PGPU_DEVICE Dev;
  rkgpu_video_units_out Vu;
  const RKG_VID_NODE_TABLE *Tab;
  ULONG RgaNode;
  uint32_t RgaSet;
  ULONG Mark;
  NTSTATUS St;

  KmdCaseBegin("core masks drive VEPU121-0..3 and RGA3-0..1 Enable, node table and 0xE11");
  RtlInitUnicodeString(&SvcPath, SvcPathStr);
  GpuLogInit(&g_VidDrv, &SvcPath);

  // 1) 缺省掩码（复现开发板 units-boot.txt 场景：全部开关与核掩码均未设）
  KmdRegEnable(TRUE);
  KmdRegClear();
  Dev = KmdDevAdd();
  RkgLockAcquire(&Dev->CtlLock);
  RkgVidSwitchesRead(Dev);
  RkgVidNodesSet(Dev);
  RkgLockRelease(&Dev->CtlLock);
  Tab = RkgVidNodeTableGet(Dev);
  RgaNode = (ULONG)RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_RGA3_0);
  RgaSet = (RgaNode != 0u) ? RkgVidNodeEngines(Tab, (uint32_t)RgaNode) : 0u;
  St = VidCallVideoUnits(Dev, &Vu);
  KCHECK(NT_SUCCESS(St) && Dev->Vid.JpegeEnable == 1u && Dev->Vid.JpegeCores == 0xFu &&
    Dev->Vid.RgaEnable == 1u && Dev->Vid.RgaCores == 0x3u &&
    Dev->Vid.Unit[RKG_VID_UNIT_JPEGE0].Enable == 1u && Dev->Vid.Unit[RKG_VID_UNIT_JPEGE1].Enable == 1u &&
    Dev->Vid.Unit[RKG_VID_UNIT_JPEGE2].Enable == 1u && Dev->Vid.Unit[RKG_VID_UNIT_JPEGE3].Enable == 1u &&
    Dev->Vid.Unit[RKG_VID_UNIT_RGA3_0].Enable == 1u && Dev->Vid.Unit[RKG_VID_UNIT_RGA3_1].Enable == 1u,
    "[board] default masks: JpegeEnable %lu mask 0x%x (en %lu/%lu/%lu/%lu), RgaEnable %lu mask 0x%x (en %lu/%lu)",
    Dev->Vid.JpegeEnable, Dev->Vid.JpegeCores,
    Dev->Vid.Unit[RKG_VID_UNIT_JPEGE0].Enable, Dev->Vid.Unit[RKG_VID_UNIT_JPEGE1].Enable,
    Dev->Vid.Unit[RKG_VID_UNIT_JPEGE2].Enable, Dev->Vid.Unit[RKG_VID_UNIT_JPEGE3].Enable,
    Dev->Vid.RgaEnable, Dev->Vid.RgaCores,
    Dev->Vid.Unit[RKG_VID_UNIT_RGA3_0].Enable, Dev->Vid.Unit[RKG_VID_UNIT_RGA3_1].Enable);
  KCHECK(RkgVidNodes(Dev) == 12u &&
    RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_JPEGE0) != 0u &&
    RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_JPEGE1) != 0u &&
    RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_JPEGE2) != 0u &&
    RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_JPEGE3) != 0u &&
    RgaNode != 0u &&
    RgaSet == ((1u << RKG_VID_ENGINE_RGA3_0) | (1u << RKG_VID_ENGINE_RGA3_1)) &&
    (Vu.Unit[RKG_VID_UNIT_JPEGE1].flags & RKGPU_VIDEO_UNITS_FLAG_SWITCH) != 0u &&
    (Vu.Unit[RKG_VID_UNIT_JPEGE2].flags & RKGPU_VIDEO_UNITS_FLAG_SWITCH) != 0u &&
    (Vu.Unit[RKG_VID_UNIT_JPEGE3].flags & RKGPU_VIDEO_UNITS_FLAG_SWITCH) != 0u &&
    (Vu.Unit[RKG_VID_UNIT_RGA3_1].flags & RKGPU_VIDEO_UNITS_FLAG_SWITCH) != 0u,
    "[board] default masks: nodes %lu (want 12: 11 video + 3D), RGA3 node %lu set 0x%x, 0xE11 flags jpe1..3=0x%x/0x%x/0x%x rga1=0x%x",
    RkgVidNodes(Dev), RgaNode, RgaSet,
    Vu.Unit[RKG_VID_UNIT_JPEGE1].flags, Vu.Unit[RKG_VID_UNIT_JPEGE2].flags,
    Vu.Unit[RKG_VID_UNIT_JPEGE3].flags, Vu.Unit[RKG_VID_UNIT_RGA3_1].flags);
  KmdDevRemove(Dev);

  // 2) 部分核掩码：VEPU121 选核 0、2（0x5），RGA3 只选核 0（0x1）
  KmdRegClear();
  KmdRegSetDword(KMD_REG_PARAMETERS, L"VideoJpegeCores", 0x5u);
  KmdRegSetDword(KMD_REG_PARAMETERS, L"VideoRgaCores", 0x1u);
  Dev = KmdDevAdd();
  Mark = KmdLogMark();
  RkgLockAcquire(&Dev->CtlLock);
  RkgVidSwitchesRead(Dev);
  RkgVidNodesSet(Dev);
  RkgLockRelease(&Dev->CtlLock);
  Tab = RkgVidNodeTableGet(Dev);
  RgaNode = (ULONG)RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_RGA3_0);
  RgaSet = (RgaNode != 0u) ? RkgVidNodeEngines(Tab, (uint32_t)RgaNode) : 0u;
  St = VidCallVideoUnits(Dev, &Vu);
  KCHECK(NT_SUCCESS(St) && RkgVidNodes(Dev) == 10u &&
    RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_JPEGE0) != 0u &&
    RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_JPEGE1) == 0u &&
    RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_JPEGE2) != 0u &&
    RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_JPEGE3) == 0u &&
    RgaNode != 0u && RgaSet == (1u << RKG_VID_ENGINE_RGA3_0) &&
    (Vu.Unit[RKG_VID_UNIT_JPEGE1].flags & RKGPU_VIDEO_UNITS_FLAG_SWITCH) == 0u &&
    (Vu.Unit[RKG_VID_UNIT_JPEGE3].flags & RKGPU_VIDEO_UNITS_FLAG_SWITCH) == 0u &&
    (Vu.Unit[RKG_VID_UNIT_RGA3_1].flags & RKGPU_VIDEO_UNITS_FLAG_SWITCH) == 0u &&
    KmdLogCount(Mark, "vdec: VEPU121-1 not reported: Parameters\\VideoJpegeCores 0x5 does not select core 1") == 1u &&
    KmdLogCount(Mark, "vdec: VEPU121-3 not reported: Parameters\\VideoJpegeCores 0x5 does not select core 3") == 1u &&
    KmdLogCount(Mark, "vdec: rga3 core 1 not joined") == 0u,
    "partial masks (jpe 0x5, rga 0x1): nodes %lu (want 10), RGA3 set 0x%x, unselected units off",
    RkgVidNodes(Dev), RgaSet);
  KmdDevRemove(Dev);

  // 3) VideoRgaCores 只选核 1（0x2）：核 0 与核 1 的 Enable 均为 0，不报 RGA3 节点，0xE11 两核均带 switch off，原因行写明主引擎未选
  KmdRegClear();
  KmdRegSetDword(KMD_REG_PARAMETERS, L"VideoRgaCores", 0x2u);
  Dev = KmdDevAdd();
  Mark = KmdLogMark();
  RkgLockAcquire(&Dev->CtlLock);
  RkgVidSwitchesRead(Dev);
  RkgVidNodesSet(Dev);
  RkgLockRelease(&Dev->CtlLock);
  Tab = RkgVidNodeTableGet(Dev);
  St = VidCallVideoUnits(Dev, &Vu);
  KCHECK(NT_SUCCESS(St) && Dev->Vid.RgaEnable == 1u && Dev->Vid.RgaCores == 0x2u &&
    Dev->Vid.Unit[RKG_VID_UNIT_RGA3_0].Enable == 0u && Dev->Vid.Unit[RKG_VID_UNIT_RGA3_1].Enable == 0u &&
    RkgVidNodes(Dev) == 11u &&
    RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_RGA3_0) == 0u &&
    RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_RGA3_1) == 0u &&
    (Vu.Unit[RKG_VID_UNIT_RGA3_0].flags & RKGPU_VIDEO_UNITS_FLAG_SWITCH) == 0u &&
    (Vu.Unit[RKG_VID_UNIT_RGA3_1].flags & RKGPU_VIDEO_UNITS_FLAG_SWITCH) == 0u &&
    KmdLogCount(Mark, "vdec: RGA3 not reported: Parameters\\VideoRgaCores 0x2 does not select core 0") == 1u &&
    KmdLogCount(Mark, "vdec: RGA3 not reported: the unit is marked broken") == 0u,
    "VideoRgaCores=0x2 (core 1 only): nodes %lu (want 11: no RGA3 node), en %lu/%lu (want 0/0), 0xE11 flags 0x%x/0x%x, log count %lu",
    RkgVidNodes(Dev), Dev->Vid.Unit[RKG_VID_UNIT_RGA3_0].Enable, Dev->Vid.Unit[RKG_VID_UNIT_RGA3_1].Enable,
    Vu.Unit[RKG_VID_UNIT_RGA3_0].flags, Vu.Unit[RKG_VID_UNIT_RGA3_1].flags,
    KmdLogCount(Mark, "vdec: RGA3 not reported: Parameters\\VideoRgaCores 0x2 does not select core 0"));
  KmdDevRemove(Dev);

  // 4) 共用开关为 0（即使掩码写了非法值）：不读掩码、不写非法掩码 W 行、不写节点原因行、各核均 off
  KmdRegClear();
  KmdRegSetDword(KMD_REG_PARAMETERS, L"VideoJpege", 0u);
  KmdRegSetDword(KMD_REG_PARAMETERS, L"VideoJpegeCores", 0x10u);
  KmdRegSetDword(KMD_REG_PARAMETERS, L"VideoRga", 0u);
  KmdRegSetDword(KMD_REG_PARAMETERS, L"VideoRgaCores", 0u);
  Dev = KmdDevAdd();
  Mark = KmdLogMark();
  RkgLockAcquire(&Dev->CtlLock);
  RkgVidSwitchesRead(Dev);
  RkgVidNodesSet(Dev);
  RkgLockRelease(&Dev->CtlLock);
  Tab = RkgVidNodeTableGet(Dev);
  KCHECK(Dev->Vid.JpegeEnable == 0u && Dev->Vid.JpegeCores == 0u &&
    Dev->Vid.RgaEnable == 0u && Dev->Vid.RgaCores == 0u &&
    Dev->Vid.Unit[RKG_VID_UNIT_JPEGE0].Enable == 0u && Dev->Vid.Unit[RKG_VID_UNIT_JPEGE1].Enable == 0u &&
    Dev->Vid.Unit[RKG_VID_UNIT_JPEGE2].Enable == 0u && Dev->Vid.Unit[RKG_VID_UNIT_JPEGE3].Enable == 0u &&
    Dev->Vid.Unit[RKG_VID_UNIT_RGA3_0].Enable == 0u && Dev->Vid.Unit[RKG_VID_UNIT_RGA3_1].Enable == 0u &&
    RkgVidNodes(Dev) == 7u &&
    RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_JPEGE0) == 0u &&
    RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_RGA3_0) == 0u &&
    KmdLogCount(Mark, "video: jpege cores:") == 0u &&
    KmdLogCount(Mark, "video: rga cores:") == 0u &&
    KmdLogCount(Mark, "vdec: VEPU121-") == 0u &&
    KmdLogCount(Mark, "vdec: RGA3 ") == 0u,
    "group switches off (VideoJpege=0, VideoRga=0): nodes %lu (want 7), no mask warning or node reason lines",
    RkgVidNodes(Dev));
  KmdDevRemove(Dev);

  // 5) 核掩码不含核 0（VideoJpege=1、VideoJpegeCores=0x2 只选核 1；VideoRga=1、VideoRgaCores=0x2 只选核 1）：
  //    全程走产品入口（RkgVidSwitchesRead -> RkgVidNodesSet -> RkgVidRtpmOnDemandArm -> RkgVidRtpmNodeUp）：
  //    * VEPU121-1 节点与组件存在，按需上电（RkgVidRtpmNodeUp）进入核 1 上电链（不被核 0 的 Enable == 0 拦截），
  //      核 0 无节点无组件、WinRefused 保持 0（完整过公共段与低速段的上/下电另在 test_kmd_vidpwr.c 测）；
  //    * RGA3 无节点无组件、两核 Enable 均为 0、0xE11 两核均显示 switch off（与节点表和原因行一致）。
  KmdRegClear();
  KmdRegSetDword(KMD_REG_PARAMETERS, L"VideoJpege", 1u);
  KmdRegSetDword(KMD_REG_PARAMETERS, L"VideoJpegeCores", 0x2u);
  KmdRegSetDword(KMD_REG_PARAMETERS, L"VideoRga", 1u);
  KmdRegSetDword(KMD_REG_PARAMETERS, L"VideoRgaCores", 0x2u);
  Dev = KmdDevAdd();
  Dev->Vid.IrqResCount = (ULONG)RKG_VID_IRQ_RES_RGA3;
  RkgLockAcquire(&Dev->CtlLock);
  RkgVidSwitchesRead(Dev);
  RkgVidNodesSet(Dev);
  RkgVidRtpmOnDemandArm(Dev);
  Tab = RkgVidNodeTableGet(Dev);
  ULONG Jpe1Node = (ULONG)RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_JPEGE1);
  ULONG Jpe1Comp = MAXULONG;
  BOOLEAN HasRgaComp = FALSE;
  for (ULONG Ck = 1u; Ck < Dev->Vid.Rtpm.Count; Ck++) {
    if (Dev->Vid.Rtpm.Comp[Ck].Node == Jpe1Node) {
      Jpe1Comp = Ck;
    }
    if (Dev->Vid.Rtpm.Comp[Ck].Kind != RKG_RTPM_KIND_DISPLAY &&
        (RkgVidNodeEngines(Tab, (uint32_t)Dev->Vid.Rtpm.Comp[Ck].Node) &
         ((1u << RKG_VID_ENGINE_RGA3_0) | (1u << RKG_VID_ENGINE_RGA3_1))) != 0u) {
      HasRgaComp = TRUE;
    }
  }
  Mark = KmdLogMark();
  BOOLEAN Jpe1Up = (Jpe1Comp != MAXULONG) ? RkgVidRtpmNodeUp(Dev, Jpe1Comp) : FALSE;
  RkgLockRelease(&Dev->CtlLock);
  St = VidCallVideoUnits(Dev, &Vu);
  KCHECK(NT_SUCCESS(St) && Dev->Vid.Unit[RKG_VID_UNIT_JPEGE0].Enable == 0u &&
    Dev->Vid.Unit[RKG_VID_UNIT_JPEGE1].Enable == 1u &&
    RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_JPEGE0) == 0u && Jpe1Node != 0u && Jpe1Comp != MAXULONG &&
    Jpe1Up == FALSE &&
    Dev->Vid.Unit[RKG_VID_UNIT_JPEGE0].WinRefused == 0u &&
    Dev->Vid.Unit[RKG_VID_UNIT_JPEGE1].WinRefused == 1u &&
    Dev->Vid.Ready[RKG_VID_UNIT_JPEGE1].Step == (LONG)RKG_VID_UNIT_STEP_PREREQ &&
    KmdLogCount(Mark, "video: jpe0 power-on chain skipped:") == 0u &&
    KmdLogCount(Mark, "video: jpe1 power-on chain skipped: the jpege window is not mapped") == 1u,
    "VideoJpegeCores=0x2 (core 1 only): node %lu comp %lu, core0 WinRefused %lu (want 0), core1 WinRefused %lu (want 1) "
    "step %ld (want prereq %u)", Jpe1Node, Jpe1Comp, Dev->Vid.Unit[RKG_VID_UNIT_JPEGE0].WinRefused,
    Dev->Vid.Unit[RKG_VID_UNIT_JPEGE1].WinRefused, Dev->Vid.Ready[RKG_VID_UNIT_JPEGE1].Step,
    (UINT)RKG_VID_UNIT_STEP_PREREQ);
  KCHECK(Dev->Vid.Unit[RKG_VID_UNIT_RGA3_0].Enable == 0u && Dev->Vid.Unit[RKG_VID_UNIT_RGA3_1].Enable == 0u &&
    RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_RGA3_0) == 0u &&
    RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_RGA3_1) == 0u &&
    HasRgaComp == FALSE &&
    (Vu.Unit[RKG_VID_UNIT_RGA3_0].flags & RKGPU_VIDEO_UNITS_FLAG_SWITCH) == 0u &&
    (Vu.Unit[RKG_VID_UNIT_RGA3_1].flags & RKGPU_VIDEO_UNITS_FLAG_SWITCH) == 0u,
    "VideoRgaCores=0x2 (core 1 only): no RGA3 node or component (HasRgaComp %u), en %lu/%lu, 0xE11 flags 0x%x/0x%x",
    (UINT)HasRgaComp, Dev->Vid.Unit[RKG_VID_UNIT_RGA3_0].Enable, Dev->Vid.Unit[RKG_VID_UNIT_RGA3_1].Enable,
    Vu.Unit[RKG_VID_UNIT_RGA3_0].flags, Vu.Unit[RKG_VID_UNIT_RGA3_1].flags);
  KmdDevRemove(Dev);

  KmdRegClear();
  KmdRegEnable(FALSE);
  KmdCaseEnd();
}

// ---- 9. POWER_CYCLE 被拒不把按需未上电的组件误记成 F0 ---------------------------------------------------------------
// 按需上电下单元平时在 F1（RtpmOff = 1、Running = FALSE）。POWER_CYCLE 在未动硬件前被拒（开关为 0、参数或状态不满足，
//   以及拿不到 CtlLock 的另一支）走 RkgVidRtpmUnsuspend 而非 RkgVidRtpmResume（不重同步）：组件保持 F1、引擎保持
//   RtpmOff = 1，随后打开上下文与提交第一笔作业照常排上电、受理入队，不因被误记成 F0 而被 RkgVidRtpmAccept 拒绝。
static VOID TestPowerCycleRefusedKeepsF1(VOID)
{
  KmdCaseBegin("power cycle refusal keeps on-demand F1 state");
  VID_RIG R;
  VidRigUp(&R, &g_VidDrv);
  PGPU_DEVICE Dev = R.Dev;
  RKG_VID_RTPM_COMP *C = &Dev->Vid.Rtpm.Comp[R.Comp];
  RK3588GPU_POWER_CYCLE_OUT PcOut;

  VidRigOnDemand(&R);
  Dev->PowerCycleTest = 0u;
  NTSTATUS stPc = RkgPowerCycleTest(Dev, 10u, RK3588GPU_PC_MODE_WARM, &PcOut);
  KCHECK(!NT_SUCCESS(stPc) && PcOut.Result.Step == RK3588GPU_PC_STEP_REFUSED &&
    Dev->Vid.RtpmStopping == 0 && C->Cur == RKG_VID_RTPM_F1 &&
    Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].RtpmOff == 1 && Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1].RtpmOff == 1,
    "refused POWER_CYCLE keeps F1 and RtpmOff: st 0x%08lx step %lu, stopping %ld (want 0), F state %u (want F1 %u), "
    "RtpmOff %ld/%ld (want 1/1)", stPc, PcOut.Result.Step, Dev->Vid.RtpmStopping, C->Cur, RKG_VID_RTPM_F1,
    Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].RtpmOff, Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1].RtpmOff);

  // 紧接着新建上下文并提交一帧：若被误记成 F0，WantOnOpen 会跳过且提交会在 Running=0, Off=0 时被拒
  ULONG pending = kshim_work_pending();
  HANDLE h = VidCtxCreate(&R);
  NTSTATUS stSub = VidSubmit(&R, h, &k_vidFrameBoard, k_vidFrameBoard.Fence0);
  LONG d0 = Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].VidQueueDepth;
  LONG d1 = Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1].VidQueueDepth;
  KCHECK(h != NULL && NT_SUCCESS(stSub) && C->ArrivedInF1 == 1 && Dev->Vid.RtpmWantUp[R.Comp] == 1 &&
    kshim_work_pending() > pending && (d0 + d1) == 1,
    "submission right after refused POWER_CYCLE still queues power-up: st 0x%08lx, ArrivedInF1 %u (want 1), "
    "wantUp %ld (want 1), pending %lu (was %lu), depth %ld+%ld (want 1)",
    stSub, C->ArrivedInF1, Dev->Vid.RtpmWantUp[R.Comp], kshim_work_pending(), pending, d0, d1);

  // 另一支（拿不到 CtlLock 时只做 Suspend + Unsuspend）：同样保持 F1 与 RtpmOff = 1
  VidRigOnDemand(&R);
  RkgVidRtpmSuspend(Dev);
  KCHECK(Dev->Vid.RtpmStopping == 1, "suspend sets RtpmStopping=1 (got %ld)", Dev->Vid.RtpmStopping);
  RkgVidRtpmUnsuspend(Dev);
  KCHECK(Dev->Vid.RtpmStopping == 0 && C->Cur == RKG_VID_RTPM_F1 &&
    Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].RtpmOff == 1 && Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1].RtpmOff == 1,
    "unsuspend keeps F1 and RtpmOff: stopping %ld (want 0), F state %u (want F1 %u), RtpmOff %ld/%ld (want 1/1)",
    Dev->Vid.RtpmStopping, C->Cur, RKG_VID_RTPM_F1,
    Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].RtpmOff, Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1].RtpmOff);

  VidRigDown(&R);
  KmdCaseEnd();
}

// ---- 10. 0xE11 结论记录的 Seq 保护：Line 与 Reason 必须在奇数窗口内写入 -----------------------------------------------
// 写线程高频交替写入两组不同的 (ElapsedMs, Hwid, Reason, Line)，保持 Ready == TRUE 且 Seq > 4 以跳过日志写入；
//   读线程按 escape.c:2405-2418 同款无锁 Seq 协议（偶数 Before == After）及 Escape 0xE11 并发读取。若 Line 或 Reason
//   写在 Seq 自增之前，读者会在偶数 Seq 下抓到新旧混杂或截断的 Line/Reason；全部移入奇数窗口后零撕裂。
typedef struct {
  PGPU_DEVICE   Dev;
  volatile LONG Done;
  ULONG         Iters;
} SEQ_WRITER_CTX;

static VOID VidReadySeqWriterThread(PVOID Arg)
{
  SEQ_WRITER_CTX *W = (SEQ_WRITER_CTX *)Arg;
  ULONG           I;

  for (I = 0u; I < W->Iters; I++) {
    if ((I & 1u) == 0u) {
      RkgVidUnitReadyLog(W->Dev, RKG_VID_UNIT_VDEC0, TRUE, 111u, 0x11111111u, 0u, "reason-111", 0u, 0u, 0u);
    } else {
      RkgVidUnitReadyLog(W->Dev, RKG_VID_UNIT_VDEC0, TRUE, 222u, 0x22222222u, 0u, "reason-222", 0u, 0u, 0u);
    }
  }
  InterlockedExchange(&W->Done, 1);
}

static VOID TestVideoUnitsReadyLogSeqLock(VOID)
{
  KmdCaseBegin("0xE11 ready conclusion Line and Reason protected by Seq odd window");
  VID_RIG R;
  VidRigUp(&R, &g_VidDrv);
  PGPU_DEVICE Dev = R.Dev;
  RKG_VID_UNIT_READY *Rec = &Dev->Vid.Ready[RKG_VID_UNIT_VDEC0];
  SEQ_WRITER_CTX W;
  ULONG ValidReads = 0u;
  ULONG EscapeReads = 0u;
  ULONG Tears = 0u;
  ULONG EscTears = 0u;
  LONG  FirstTearMs = 0;
  char  FirstTearLine[RKG_VID_UNIT_LINE_CHARS];
  char  FirstTearReason[RKG_VID_UNIT_REASON_CHARS];

  FirstTearLine[0] = '\0';
  FirstTearReason[0] = '\0';
  // 先写 3 次使 Seq == 6 (> 4) 且 Ready == 1：后续循环中 Shown 恒为 FALSE，不碰全局日志环
  RkgVidUnitReadyLog(Dev, RKG_VID_UNIT_VDEC0, TRUE, 111u, 0x11111111u, 0u, "reason-111", 0u, 0u, 0u);
  RkgVidUnitReadyLog(Dev, RKG_VID_UNIT_VDEC0, TRUE, 222u, 0x22222222u, 0u, "reason-222", 0u, 0u, 0u);
  RkgVidUnitReadyLog(Dev, RKG_VID_UNIT_VDEC0, TRUE, 111u, 0x11111111u, 0u, "reason-111", 0u, 0u, 0u);

  W.Dev = Dev;
  W.Done = 0;
  W.Iters = 150000u;
  PVOID Thr = kshim_thread_start(VidReadySeqWriterThread, &W);
  ULONG Loop = 0u;
  while (InterlockedCompareExchange(&W.Done, 0, 0) == 0) {
    LONG Before = InterlockedCompareExchange(&Rec->Seq, 0, 0);
    if ((Before & 1) == 0) {
      RKG_VID_UNIT_READY Snap = *Rec;
      LONG After = InterlockedCompareExchange(&Rec->Seq, 0, 0);
      if (Before == After && Snap.Have != 0) {
        BOOLEAN Match = FALSE;
        ValidReads++;
        if (Snap.ElapsedMs == 111 && Snap.Hwid == 0x11111111 &&
            strcmp(Snap.Reason, "reason-111") == 0 &&
            strstr(Snap.Line, "ready in 111 ms") != NULL &&
            strstr(Snap.Line, "0x11111111") != NULL) {
          Match = TRUE;
        } else if (Snap.ElapsedMs == 222 && Snap.Hwid == 0x22222222 &&
                   strcmp(Snap.Reason, "reason-222") == 0 &&
                   strstr(Snap.Line, "ready in 222 ms") != NULL &&
                   strstr(Snap.Line, "0x22222222") != NULL) {
          Match = TRUE;
        }
        if (!Match) {
          if (Tears == 0u) {
            FirstTearMs = Snap.ElapsedMs;
            RtlStringCchCopyA(FirstTearLine, ARRAYSIZE(FirstTearLine), Snap.Line);
            RtlStringCchCopyA(FirstTearReason, ARRAYSIZE(FirstTearReason), Snap.Reason);
          }
          Tears++;
        }
      }
    }
    if ((Loop++ & 63u) == 0u) {
      rkgpu_video_units_out Vu;
      if (NT_SUCCESS(VidCallVideoUnits(Dev, &Vu)) &&
          (Vu.Unit[RKG_VID_UNIT_VDEC0].flags & RKGPU_VIDEO_UNITS_FLAG_HAVE) != 0u) {
        const rkgpu_video_units_unit *P = &Vu.Unit[RKG_VID_UNIT_VDEC0];
        BOOLEAN OkE = ((P->elapsed_ms == 111u && P->hwid == 0x11111111u &&
                        strstr(P->line, "ready in 111 ms") != NULL) ||
                       (P->elapsed_ms == 222u && P->hwid == 0x22222222u &&
                        strstr(P->line, "ready in 222 ms") != NULL));
        EscapeReads++;
        if (!OkE) {
          EscTears++;
        }
      }
    }
  }
  kshim_thread_join(Thr);
  KCHECK(ValidReads > 0u && Tears == 0u && EscTears == 0u,
    "0xE11 Seq lock sees 0 torn snapshots: validReads %lu, escapeReads %lu, tears %lu, escTears %lu "
    "(first tear: ms=%ld reason=\"%s\" line=\"%s\")",
    ValidReads, EscapeReads, Tears, EscTears, FirstTearMs, FirstTearReason, FirstTearLine);
  VidRigDown(&R);
  KmdCaseEnd();
}

// ---- 11. 混合调度（HwSch=1）：节点表、GetNodeMetadata 按节点标志、QAI、CreateContext、提交、抢占、查询/复位与硬件调度 DDI 拒绝 ----
// WDDM 混合调度下节点 0 声明硬件调度（ContextSchedulingSupported=1, RingBufferFenceRelease=1, MaxInFlightHwQueueBuffers=0），
//   视频节点（节点 1..11）仍由驱动软件调度（三个调度标志位全为 0）。本用例在 Eng->HwSch = RKG_HWSCH_ON 且
//   Eng->HwSchActive = 1 下核对：
//   1. 对照软件调度基线（HwSchActive=0）：节点 0 的 GetNodeMetadata 报 0/0/0；
//   2. 切到 HwSch=1 后 RkgVidNodesSet 报出全部 12 个节点与 12 个运行时电源组件，且 QAI DRIVERCAPS
//      （NbAsymetricProcessingNodes）与 PHYSICALADAPTERCAPS（NumExecutionNodes）均报 12；
//   3. GetNodeMetadata 对节点 0 报 1/1/0，对全部 11 个视频节点报 0/0/0，越界节点 12 返回 STATUS_INVALID_PARAMETER；
//   4. CreateContext 在视频节点上带 HwQueueSupported=1 被拒绝（STATUS_NOT_SUPPORTED，计 CtxHwQueue）；带 0 建出视频上下文；
//   5. SubmitCommandVirtual 与 PreemptCommand 在 HwSchActive=1 下对视频上下文/节点照常工作；
//   6. QueryDependentEngineGroup、QueryEngineStatus、CalibrateGpuClock 与 ResetEngine 照常服务视频节点；
//   7. 硬件调度专属 DDI（CreateHwContext、CreateHwQueue、ResetHwEngine、SetSchedulingLogBuffer）对视频节点/视频上下文均拒绝。
static VOID TestHwSchMixedNodesAndSubmit(VOID)
{
  KmdCaseBegin("hwsch mixed scheduling: video nodes, metadata flags, create context, submit and queries");
  VID_RIG R;
  VidRigUp(&R, &g_VidDrv);
  PGPU_DEVICE Dev = R.Dev;

  // 软件调度基线对照（HwSchActive = 0）：节点 0 的 GetNodeMetadata 三个调度标志位全为 0
  Dev->Eng->HwSch = RKG_HWSCH_OFF;
  Dev->Eng->HwSchActive = 0u;
  DXGKARG_GETNODEMETADATA m0Sw;
  RtlZeroMemory(&m0Sw, sizeof m0Sw);
  NTSTATUS st0Sw = RkgDxgkGetNodeMetadata(Dev, 0u, &m0Sw);
  KCHECK(NT_SUCCESS(st0Sw) && m0Sw.EngineType == DXGK_ENGINE_TYPE_3D &&
    m0Sw.Flags.ContextSchedulingSupported == 0 && m0Sw.Flags.RingBufferFenceRelease == 0 &&
    m0Sw.Flags.MaxInFlightHwQueueBuffers == 0,
    "node 0 GetNodeMetadata baseline (HwSchActive=0): st 0x%08lx type %d sched %u/%u/%u (want 0/0/0)",
    st0Sw, (int)m0Sw.EngineType, (UINT)m0Sw.Flags.ContextSchedulingSupported,
    (UINT)m0Sw.Flags.RingBufferFenceRelease, (UINT)m0Sw.Flags.MaxInFlightHwQueueBuffers);

  // 打开全部 14 个视频单元并置 HwSch = 1 / HwSchActive = 1，重建节点表与组件表
  Dev->Eng->HwSch = RKG_HWSCH_ON;
  Dev->Eng->HwSchActive = 1u;
  for (ULONG u = 0; u < (ULONG)RKG_VID_UNIT_COUNT; u++) {
    Dev->Vid.Unit[u].Enable = 1u;
    Dev->Vid.Unit[u].State = RKG_VID_ST_OK;
  }
  Dev->Vid.JpegeEnable = 1u;
  Dev->Vid.JpegeCores = 0xFu;
  Dev->Vid.RgaEnable = 1u;
  Dev->Vid.RgaCores = 0x3u;
  RkgLockAcquire(&Dev->CtlLock);
  RkgVidNodesSet(Dev);
  RkgLockRelease(&Dev->CtlLock);
  ULONG nodes = RkgVidNodes(Dev);
  KCHECK(nodes == RKG_VID_NODE_COUNT_MAX && Dev->Vid.Rtpm.Count == RKG_VID_NODE_COUNT_MAX,
    "HwSch=1 reports all %u nodes and %u rtpm components (got nodes %lu, comps %lu)",
    (UINT)RKG_VID_NODE_COUNT_MAX, (UINT)RKG_VID_NODE_COUNT_MAX, nodes, (ULONG)Dev->Vid.Rtpm.Count);

  // QAI DRIVERCAPS 与 PHYSICALADAPTERCAPS 在 HwSch=1 下均报 12 个节点
  DXGK_DRIVERCAPS dCaps;
  DXGKARG_QUERYADAPTERINFO qai;
  RtlZeroMemory(&dCaps, sizeof dCaps);
  RtlZeroMemory(&qai, sizeof qai);
  qai.Type = DXGKQAITYPE_DRIVERCAPS;
  qai.pOutputData = &dCaps;
  qai.OutputDataSize = sizeof dCaps;
  NTSTATUS stDrvCaps = RkgDxgkQueryAdapterInfo(Dev, &qai);

  HANDLE savedHandle = Dev->DxgkDeviceHandle;
  if (Dev->DxgkDeviceHandle == NULL) {
    Dev->DxgkDeviceHandle = (HANDLE)(ULONG_PTR)0x1234;
  }
  DXGK_QUERYPHYSICALADAPTERCAPSIN pIn;
  DXGK_PHYSICALADAPTERCAPS pCaps;
  RtlZeroMemory(&pIn, sizeof pIn);
  RtlZeroMemory(&pCaps, sizeof pCaps);
  RtlZeroMemory(&qai, sizeof qai);
  qai.Type = DXGKQAITYPE_PHYSICALADAPTERCAPS;
  qai.pInputData = &pIn;
  qai.InputDataSize = sizeof pIn;
  qai.pOutputData = &pCaps;
  qai.OutputDataSize = sizeof pCaps;
  NTSTATUS stPhysCaps = RkgDxgkQueryAdapterInfo(Dev, &qai);
  Dev->DxgkDeviceHandle = savedHandle;
  KCHECK(NT_SUCCESS(stDrvCaps) && dCaps.GpuEngineTopology.NbAsymetricProcessingNodes == RKG_VID_NODE_COUNT_MAX &&
    NT_SUCCESS(stPhysCaps) && pCaps.NumExecutionNodes == RKG_VID_NODE_COUNT_MAX,
    "HwSch=1 QAI node counts: DRIVERCAPS st 0x%08lx nodes %u, PHYSICALADAPTERCAPS st 0x%08lx nodes %u (want %u/%u)",
    stDrvCaps, dCaps.GpuEngineTopology.NbAsymetricProcessingNodes, stPhysCaps, (UINT)pCaps.NumExecutionNodes,
    (UINT)RKG_VID_NODE_COUNT_MAX, (UINT)RKG_VID_NODE_COUNT_MAX);

  // GetNodeMetadata：节点 0 报 1/1/0，节点 1..11 报 0/0/0，越界节点 12 拒
  DXGKARG_GETNODEMETADATA m0;
  RtlZeroMemory(&m0, sizeof m0);
  NTSTATUS st0 = RkgDxgkGetNodeMetadata(Dev, 0u, &m0);
  KCHECK(NT_SUCCESS(st0) && m0.EngineType == DXGK_ENGINE_TYPE_3D &&
    m0.Flags.ContextSchedulingSupported == 1 && m0.Flags.RingBufferFenceRelease == 1 &&
    m0.Flags.MaxInFlightHwQueueBuffers == 0 && m0.GpuMmuSupported != FALSE && m0.IoMmuSupported == FALSE,
    "node 0 GetNodeMetadata under HwSch=1: st 0x%08lx type %d sched %u/%u/%u (want 1/1/0)",
    st0, (int)m0.EngineType, (UINT)m0.Flags.ContextSchedulingSupported,
    (UINT)m0.Flags.RingBufferFenceRelease, (UINT)m0.Flags.MaxInFlightHwQueueBuffers);

  ULONG badVidMeta = 0u;
  for (UINT ord = RKG_VID_NODE_DECODE; ord < nodes; ord++) {
    DXGKARG_GETNODEMETADATA mv;
    RtlZeroMemory(&mv, sizeof mv);
    NTSTATUS stv = RkgDxgkGetNodeMetadata(Dev, ord, &mv);
    if (!NT_SUCCESS(stv) || mv.Flags.ContextSchedulingSupported != 0 ||
        mv.Flags.RingBufferFenceRelease != 0 || mv.Flags.MaxInFlightHwQueueBuffers != 0 ||
        mv.GpuMmuSupported == FALSE || mv.IoMmuSupported != FALSE || mv.FriendlyName[0] == L'\0') {
      badVidMeta++;
    }
  }
  DXGKARG_GETNODEMETADATA mBad;
  RtlZeroMemory(&mBad, sizeof mBad);
  NTSTATUS stBad = RkgDxgkGetNodeMetadata(Dev, nodes, &mBad);
  KCHECK(badVidMeta == 0u && stBad == STATUS_INVALID_PARAMETER,
    "video nodes 1..%lu GetNodeMetadata all report sched 0/0/0 (bad %lu); node %lu refused 0x%08lx",
    nodes - 1u, badVidMeta, nodes, stBad);

  // CreateContext：视频节点带 HwQueueSupported=1 被拒绝（STATUS_NOT_SUPPORTED），带 0 成功
  RKG_VID_CTX_PRIV priv;
  RtlZeroMemory(&priv, sizeof priv);
  priv.Magic = RKG_VID_CTX_PRIV_MAGIC;
  priv.Version = RKG_VID_CTX_PRIV_VERSION;
  priv.Unit = RKG_VID_SUB_UNIT_VDPU381;
  DXGKARG_CREATECONTEXT ccBad;
  RtlZeroMemory(&ccBad, sizeof ccBad);
  ccBad.NodeOrdinal = RKG_VID_NODE_DECODE;
  ccBad.Flags.HwQueueSupported = 1;
  ccBad.pPrivateDriverData = &priv;
  ccBad.PrivateDriverDataSize = sizeof priv;
  NTSTATUS stHwq1 = RkgDxgkCreateContext(R.hDevice, &ccBad);
  NTSTATUS stHwq2 = RkgDxgkCreateContext(R.hDevice, &ccBad);
  KCHECK(stHwq1 == STATUS_NOT_SUPPORTED && stHwq2 == STATUS_NOT_SUPPORTED &&
    Dev->Vid.CtxHwQueue == 2 && ccBad.hContext == NULL,
    "video CreateContext with HwQueueSupported=1 refused twice: 0x%08lx / 0x%08lx, CtxHwQueue %ld (want 2)",
    stHwq1, stHwq2, Dev->Vid.CtxHwQueue);

  HANDLE hCtx = VidCtxCreate(&R);
  KCHECK(hCtx != NULL, "video CreateContext with HwQueueSupported=0 succeeds under HwSch=1: hContext %p", hCtx);

  // SubmitCommandVirtual 与 PreemptCommand：HwSchActive=1 下向视频上下文提交一帧照常入队，节点 1 抢占照常成功
  VidNodeToF1(&R);
  NTSTATUS stSub = VidSubmit(&R, hCtx, &k_vidFrameBoard, k_vidFrameBoard.Fence0);
  LONG okTot = Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].VidSubmitOk + Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1].VidSubmitOk;
  LONG depTot = Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].VidQueueDepth + Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1].VidQueueDepth;
  DXGKARG_PREEMPTCOMMAND pre;
  RtlZeroMemory(&pre, sizeof pre);
  pre.NodeOrdinal = RKG_VID_NODE_DECODE;
  pre.EngineOrdinal = 0u;
  pre.PreemptionFenceId = 99u;
  NTSTATUS stPre = RkgDxgkPreemptCommand(Dev, &pre);
  KCHECK(NT_SUCCESS(stSub) && okTot == 1 && depTot == 1 && NT_SUCCESS(stPre),
    "video SubmitCommandVirtual & PreemptCommand under HwSch=1: sub 0x%08lx ok %ld depth %ld, preempt 0x%08lx",
    stSub, okTot, depTot, stPre);

  // 节点查询与单引擎复位：在 HwSchActive=1 下全部受理视频节点
  DXGKARG_QUERYDEPENDENTENGINEGROUP dep;
  RtlZeroMemory(&dep, sizeof dep);
  dep.NodeOrdinal = RKG_VID_NODE_DECODE;
  NTSTATUS stDep = RkgDxgkQueryDependentEngineGroup(Dev, &dep);
  DXGKARG_QUERYENGINESTATUS qes;
  RtlZeroMemory(&qes, sizeof qes);
  qes.NodeOrdinal = RKG_VID_NODE_DECODE;
  NTSTATUS stQes = RkgDxgkQueryEngineStatus(Dev, &qes);
  DXGKARG_CALIBRATEGPUCLOCK cal;
  RtlZeroMemory(&cal, sizeof cal);
  NTSTATUS stCalOk = RkgDxgkCalibrateGpuClock(Dev, RKG_VID_NODE_DECODE, 0u, &cal);
  NTSTATUS stCalOob = RkgDxgkCalibrateGpuClock(Dev, nodes, 0u, &cal);
  DXGKARG_RESETENGINE rst;
  RtlZeroMemory(&rst, sizeof rst);
  rst.NodeOrdinal = RKG_VID_NODE_DECODE;
  NTSTATUS stRst = RkgDxgkResetEngine(Dev, &rst);
  KCHECK(NT_SUCCESS(stDep) && dep.DependentNodeOrdinalMask == (1u << RKG_VID_NODE_DECODE) &&
    NT_SUCCESS(stQes) && qes.EngineStatus.Responsive == 1 &&
    stCalOk != STATUS_INVALID_PARAMETER && stCalOob == STATUS_INVALID_PARAMETER &&
    NT_SUCCESS(stRst),
    "HwSch=1 video queries/reset: dep 0x%08lx mask 0x%x, status 0x%08lx resp %u, cal 0x%08lx/0x%08lx, reset 0x%08lx",
    stDep, dep.DependentNodeOrdinalMask, stQes, (UINT)qes.EngineStatus.Responsive, stCalOk, stCalOob, stRst);

  // 硬件调度专属 DDI 误落到视频节点/视频上下文时一律拒绝（仅服务节点 0）
  DXGKARG_CREATEHWCONTEXT chc;
  RtlZeroMemory(&chc, sizeof chc);
  chc.NodeOrdinal = RKG_VID_NODE_DECODE;
  NTSTATUS stChc = RkgDxgkCreateHwContext(R.hDevice, &chc);

  DXGKARG_CREATEHWQUEUE chq;
  RtlZeroMemory(&chq, sizeof chq);
  NTSTATUS stChq = RkgDxgkCreateHwQueue(hCtx, &chq);

  DXGKARG_RESETHWENGINE rhe;
  RtlZeroMemory(&rhe, sizeof rhe);
  rhe.NodeOrdinal = RKG_VID_NODE_DECODE;
  rhe.EngineOrdinal = 0u;
  NTSTATUS stRhe = RkgDxgkResetHwEngine(Dev, &rhe);

  DXGKARG_SETSCHEDULINGLOGBUFFER slb;
  RtlZeroMemory(&slb, sizeof slb);
  slb.NodeOrdinal = RKG_VID_NODE_DECODE;
  slb.EngineOrdinal = 0u;
  NTSTATUS stSlb = RkgDxgkSetSchedulingLogBuffer(Dev, &slb);

  KCHECK(!NT_SUCCESS(stChc) && !NT_SUCCESS(stChq) && !NT_SUCCESS(stRhe) && !NT_SUCCESS(stSlb),
    "HwSch-only DDIs reject video node/context: CreateHwContext 0x%08lx, CreateHwQueue 0x%08lx, "
    "ResetHwEngine 0x%08lx, SetSchedulingLogBuffer 0x%08lx", stChc, stChq, stRhe, stSlb);

  VidRigDown(&R);
  KmdCaseEnd();
}

// ---- 12. 混合调度（HwSch=1）下的按需上电与空闲下电 -------------------------------------------------------------
// 验证视频按需上电在 HwSch=1 下与软件调度完全一致：
//   1. StartDevice 序列（RkgVidNodesSet + RkgVidRtpmOnDemandArm）在 HwSch=1 下把视频组件置 F1，0xE08 Running=1、0xE11 powered=0；
//   2. 首次 CreateContext 触发按需上电工作项，vidVdec0LifeUp 不再因 HwSch=1 停在 RKG_VID_UNIT_STEP_HWSCH，而是进入窗口前置校验
//      （Step == RKG_VID_UNIT_STEP_PREREQ）；
//   3. 编码（RkgVidVencLifeUp）、RGA3（RkgVidRga3LifeUp）与 IEP2（RkgVidIep2ChainUp）在 HwSch=1 下均不再因 HwSch 跳过，
//      分别落到真实前置条件（WIN / IRQ）；
//   4. 第一笔 F1 提交入队并排上电工作项（ArrivedInF1 == 1）；回 F0 后空闲超时回到 F1（ToF1 加一、0xE08 Running 仍为 1）。
static VOID TestHwSchOnDemandPower(VOID)
{
  KmdCaseBegin("hwsch mixed scheduling: video on-demand power-on and idle power-down");
  VID_RIG R;
  VidRigUp(&R, &g_VidDrv);
  PGPU_DEVICE Dev = R.Dev;
  Dev->Eng->HwSch = RKG_HWSCH_ON;
  Dev->Eng->HwSchActive = 1u;
  RkgLockAcquire(&Dev->CtlLock);
  RkgVidNodesSet(Dev);
  RkgLockRelease(&Dev->CtlLock);
  R.Comp = MAXULONG;
  for (ULONG k = 0; k < Dev->Vid.Rtpm.Count; k++) {
    if (Dev->Vid.Rtpm.Comp[k].Node == RKG_VID_NODE_DECODE) {
      R.Comp = k;
      break;
    }
  }
  KCHECK(RkgVidNodes(Dev) >= 2u && R.Comp != MAXULONG,
    "HwSch=1 node & rtpm table ready: nodes %lu, decode comp %lu of %lu",
    RkgVidNodes(Dev), R.Comp, (ULONG)Dev->Vid.Rtpm.Count);

  RKG_VID_RTPM_COMP *C = &Dev->Vid.Rtpm.Comp[R.Comp];
  VidRigOnDemand(&R);
  rkgpu_video_state Vs;
  rkgpu_video_units_out Vu;
  NTSTATUS stS = VidCallVideoState(Dev, &Vs);
  NTSTATUS stU = VidCallVideoUnits(Dev, &Vu);
  KCHECK(NT_SUCCESS(stS) && NT_SUCCESS(stU) && C->Cur == RKG_VID_RTPM_F1 &&
    Vs.VideoEnable == 1u && Vs.Running == 1u && Vs.VdecNode == RKG_VID_NODE_DECODE &&
    Vu.powered == 0u && Dev->Vid.Ready[RKG_VID_UNIT_VDEC0].Have == 0,
    "HwSch=1 on-demand armed: F state %u (want F1), 0xE08 Running %u VdecNode %u (want 1/1), 0xE11 powered %u (want 0)",
    C->Cur, Vs.Running, Vs.VdecNode, Vu.powered);

  // 首次 CreateContext 触发上电工作项：vdec0 不再写 STEP_HWSCH，而是越过 HwSch 落到 STEP_PREREQ（无窗口）
  HANDLE hCtx = VidCtxCreate(&R);
  ULONG runs = kshim_work_run_all();
  KCHECK(hCtx != NULL && runs >= 1u &&
    Dev->Vid.Ready[RKG_VID_UNIT_VDEC0].Have == 1 &&
    Dev->Vid.Ready[RKG_VID_UNIT_VDEC0].Step == (LONG)RKG_VID_UNIT_STEP_PREREQ &&
    Dev->Vid.Ready[RKG_VID_UNIT_VDEC0].Step != (LONG)RKG_VID_UNIT_STEP_HWSCH,
    "HwSch=1 vdec0 chain not skipped by HwSch: runs %lu, step %ld (want PREREQ %u, not HWSCH %u)",
    runs, Dev->Vid.Ready[RKG_VID_UNIT_VDEC0].Step, (UINT)RKG_VID_UNIT_STEP_PREREQ, (UINT)RKG_VID_UNIT_STEP_HWSCH);

  // 直接核对 venc0 / rga3 / iep2 三条上电链在 HwSch=1 下均不因 HwSch 跳过，而落到真实前置条件（WIN / IRQ）
  Dev->Vid.Unit[RKG_VID_UNIT_VENC0].Enable = 1u;
  Dev->Vid.RgaEnable = 1u;
  Dev->Vid.Unit[RKG_VID_UNIT_RGA3_0].Enable = 1u;
  Dev->Vid.Unit[RKG_VID_UNIT_IEP2].Enable = 1u;
  RkgLockAcquire(&Dev->CtlLock);
  RkgVidVencLifeUp(Dev);
  RkgVidRga3LifeUp(Dev);
  RkgVidIep2ChainUp(Dev);
  RkgLockRelease(&Dev->CtlLock);
  KCHECK(Dev->Vid.EncSkipCount[RKG_VID_VENC_SKIP_HWSCH] == 0u &&
    Dev->Vid.EncSkipCount[RKG_VID_VENC_SKIP_WIN] == 1u &&
    Dev->Vid.RgaIrqRefused == 1u && Dev->Vid.Iep2IrqRefused == 1u,
    "HwSch=1 venc/rga3/iep2 chains bypass HwSch and reach real prereqs: venc hwsch=%lu win=%lu, rga irq=%lu, iep2 irq=%lu",
    Dev->Vid.EncSkipCount[RKG_VID_VENC_SKIP_HWSCH], Dev->Vid.EncSkipCount[RKG_VID_VENC_SKIP_WIN],
    Dev->Vid.RgaIrqRefused, Dev->Vid.Iep2IrqRefused);

  // 第一笔 F1 提交入队并排上电工作项；置 F0 后空闲计时器将其带回 F1，0xE08 Running 保持 1
  VidRigOnDemand(&R);
  ULONG pend = kshim_work_pending();
  NTSTATUS stSub = VidSubmit(&R, hCtx, &k_vidFrameBoard, k_vidFrameBoard.Fence0);
  KCHECK(NT_SUCCESS(stSub) && C->ArrivedInF1 == 1u && Dev->Vid.RtpmWantUp[R.Comp] == 1 &&
    kshim_work_pending() == pend + 1u,
    "HwSch=1 first submit in F1 queues power-up: st 0x%08lx, ArrivedInF1 %u, wantUp %ld, pending %lu",
    stSub, C->ArrivedInF1, Dev->Vid.RtpmWantUp[R.Comp], kshim_work_pending());
  (VOID)RkgVidJobPurge(Dev, 0ull, TRUE, "hwsch idle test clear");
  (VOID)kshim_work_run_all();
  VidRigNodeUp(&R);
  uint32_t tof1 = C->ToF1;
  RkgLockAcquire(&Dev->CtlLock);
  RkgVidRtpmIdleStart(Dev);
  RkgLockRelease(&Dev->CtlLock);
  kshim_clock_advance_us((ULONG64)RKG_VID_RTPM_IDLE_MS * 1000ull + 50000ull);
  (VOID)kshim_dpc_run_all();
  ULONG idleRuns = kshim_work_run_all();
  stS = VidCallVideoState(Dev, &Vs);
  KCHECK(idleRuns >= 1u && C->Cur == RKG_VID_RTPM_F1 && C->ToF1 == tof1 + 1u &&
    Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].RtpmOff == 1 && NT_SUCCESS(stS) && Vs.Running == 1u,
    "HwSch=1 idle power-down returns to F1 while 0xE08 Running stays 1: runs %lu, Cur %u, ToF1 %u (want %u), Running %u",
    idleRuns, C->Cur, C->ToF1, tof1 + 1u, Vs.Running);

  VidRigDown(&R);
  KmdCaseEnd();
}

// ---- 13. 编码节点按需未上电时的拒收计数 -------------------------------------------------------------------------
// 按需上电下 VEPU580 已入节点表但尚未上电（Running == FALSE、UpCount == 0、RtpmOff == 1）。
//   复现开发板 vencprobe -reject -h264e：建编码上下文后异步上电尚未完成（UpCount 仍为 0）时，
//   1. 先交 3088 字节解码私有数据（reject_short_priv）：被拒后 0xE08 VIDEO_STATE.EncReject 必须当场变为 1（不滞后到上电）；
//   2. 再交 16408 字节坏魔数写表（reject_magic）：0xE08 VIDEO_STATE.EncReject 当场从 1 增到 2（增量恰为 1，不出现 0 -> 2）；
//   3. 此后单元完成上电（UpCount 0 -> 1）：累计计数保持 2，不重算也不跳变。
static VOID TestEncRejectUnpoweredCountsImmediately(VOID)
{
  KmdCaseBegin("encode reject counted immediately while unit is unpowered");
  VID_RIG R;
  VidRigUp(&R, &g_VidDrv);
  PGPU_DEVICE Dev = R.Dev;

  // 打开 VEPU580 并重建节点表与按需 F1 状态（UpCount 保持 0、Running 为 FALSE）
  Dev->Vid.Unit[RKG_VID_UNIT_VENC0].Enable = 1u;
  Dev->Vid.Unit[RKG_VID_UNIT_VENC0].State = RKG_VID_ST_OK;
  Dev->Vid.Unit[RKG_VID_UNIT_VENC0].UpCount = 0ul;
  RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VENC0, FALSE);
  RkgLockAcquire(&Dev->CtlLock);
  RkgVidNodesSet(Dev);
  RkgVidRtpmOnDemandArm(Dev);
  RkgLockRelease(&Dev->CtlLock);

  const RKG_VID_NODE_TABLE *Tab = RkgVidNodeTableGet(Dev);
  ULONG encNode = (ULONG)RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_VENC0);
  KCHECK(encNode != RKG_VID_NODE_3D &&
    Dev->Vid.Unit[RKG_VID_UNIT_VENC0].Running == FALSE &&
    Dev->Vid.Unit[RKG_VID_UNIT_VENC0].UpCount == 0ul &&
    Dev->Vid.Eng[RKG_VID_ENGINE_VENC0].RtpmOff == 1,
    "venc0 armed unpowered in F1: encNode %lu, running %u, upCount %lu, RtpmOff %ld",
    encNode, (UINT)Dev->Vid.Unit[RKG_VID_UNIT_VENC0].Running,
    Dev->Vid.Unit[RKG_VID_UNIT_VENC0].UpCount,
    Dev->Vid.Eng[RKG_VID_ENGINE_VENC0].RtpmOff);

  // 建编码上下文（不跑上电工作项，复现开发板异步上电尚未完成时的窗口）
  RKG_VID_CTX_PRIV cpriv;
  RtlZeroMemory(&cpriv, sizeof cpriv);
  cpriv.Magic = RKG_VID_CTX_PRIV_MAGIC;
  cpriv.Version = RKG_VID_CTX_PRIV_VERSION;
  cpriv.Unit = RKG_VID_SUB_UNIT_VEPU580;
  DXGKARG_CREATECONTEXT cc;
  RtlZeroMemory(&cc, sizeof cc);
  cc.NodeOrdinal = encNode;
  cc.pPrivateDriverData = &cpriv;
  cc.PrivateDriverDataSize = sizeof cpriv;
  NTSTATUS stCtx = RkgDxgkCreateContext(R.hDevice, &cc);
  KCHECK(NT_SUCCESS(stCtx) && cc.hContext != NULL,
    "CreateContext on encode node %lu (unit %u): status 0x%08lx hContext %p",
    encNode, (UINT)RKG_VID_SUB_UNIT_VEPU580, stCtx, cc.hContext);
  if (cc.hContext != NULL) {
    R.hCtx[R.Ctx++] = cc.hContext;
  }

  rkgpu_video_state Vs0, Vs1, Vs2, Vs3;
  NTSTATUS st0 = VidCallVideoState(Dev, &Vs0);
  KCHECK(NT_SUCCESS(st0) && Vs0.EncNode == encNode && Vs0.EncSubmit == 0u && Vs0.EncReject == 0u,
    "initial 0xE08 before any encode submit: st 0x%08lx EncNode %u EncSubmit %u EncReject %u (want %lu/0/0)",
    st0, Vs0.EncNode, Vs0.EncSubmit, Vs0.EncReject, encNode);

  // 1) reject_short_priv：把 3088 字节解码私有数据提交到编码节点，单元仍未上电（UpCount == 0）
  static RKG_VID_SUB_PRIV shortPriv;
  RtlZeroMemory(&shortPriv, sizeof shortPriv);
  shortPriv.Magic = RKG_VID_SUB_PRIV_MAGIC;
  shortPriv.Version = RKG_VID_SUB_PRIV_VERSION;
  shortPriv.Unit = RKG_VID_SUB_UNIT_VEPU580;
  DXGKARG_SUBMITCOMMANDVIRTUAL sub1;
  RtlZeroMemory(&sub1, sizeof sub1);
  sub1.hContext = cc.hContext;
  sub1.DmaBufferVirtualAddress = BOARD_RESV_START + RKG_RESV_SIZE;
  sub1.DmaBufferSize = 4096u;
  sub1.pDmaBufferPrivateData = &shortPriv;
  sub1.DmaBufferPrivateDataSize = sizeof shortPriv;
  sub1.DmaBufferUmdPrivateDataSize = sizeof shortPriv;
  sub1.SubmissionFenceId = 1u;
  NTSTATUS stSub1 = RkgDxgkSubmitCommandVirtual(Dev, &sub1);
  NTSTATUS st1 = VidCallVideoState(Dev, &Vs1);
  KCHECK(NT_SUCCESS(stSub1) && NT_SUCCESS(st1) &&
    Dev->Vid.Unit[RKG_VID_UNIT_VENC0].UpCount == 0ul &&
    Vs1.EncSubmit == 1u && Vs1.EncReject == 1u,
    "reject_short_priv while unpowered (UpCount=%lu) must count immediately: sub 0x%08lx esc 0x%08lx "
    "EncSubmit %u EncReject %u (want 1/1)",
    Dev->Vid.Unit[RKG_VID_UNIT_VENC0].UpCount, stSub1, st1, Vs1.EncSubmit, Vs1.EncReject);

  // 2) reject_magic：16408 字节编码写表带坏魔数，单元仍未上电 -> 计数从 1 增到 2（不出现 0 -> 2）
  static RKG_VID_SUB_ENC_PRIV badMagic;
  RtlZeroMemory(&badMagic, sizeof badMagic);
  badMagic.Table.Magic = 0xDEADBEEFu;
  badMagic.Table.Version = RKG_VID_SUB_PRIV_VERSION;
  badMagic.Table.Unit = RKG_VID_SUB_UNIT_VEPU580;
  badMagic.Table.Count = 1u;
  DXGKARG_SUBMITCOMMANDVIRTUAL sub2;
  RtlZeroMemory(&sub2, sizeof sub2);
  sub2.hContext = cc.hContext;
  sub2.DmaBufferVirtualAddress = BOARD_RESV_START + RKG_RESV_SIZE;
  sub2.DmaBufferSize = 4096u;
  sub2.pDmaBufferPrivateData = &badMagic;
  sub2.DmaBufferPrivateDataSize = sizeof badMagic;
  sub2.DmaBufferUmdPrivateDataSize = sizeof badMagic;
  sub2.SubmissionFenceId = 2u;
  NTSTATUS stSub2 = RkgDxgkSubmitCommandVirtual(Dev, &sub2);
  NTSTATUS st2 = VidCallVideoState(Dev, &Vs2);
  KCHECK(NT_SUCCESS(stSub2) && NT_SUCCESS(st2) &&
    Dev->Vid.Unit[RKG_VID_UNIT_VENC0].UpCount == 0ul &&
    Vs2.EncSubmit == 2u && Vs2.EncReject == 2u,
    "reject_magic while unpowered (UpCount=%lu) advances EncReject 1->2: sub 0x%08lx esc 0x%08lx "
    "EncSubmit %u EncReject %u (want 2/2)",
    Dev->Vid.Unit[RKG_VID_UNIT_VENC0].UpCount, stSub2, st2, Vs2.EncSubmit, Vs2.EncReject);

  // 3) 随后单元上电（UpCount 0 -> 1）：累计计数保持 2，不重算也不跳变
  Dev->Vid.Unit[RKG_VID_UNIT_VENC0].UpCount = 1ul;
  RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VENC0, TRUE);
  NTSTATUS st3 = VidCallVideoState(Dev, &Vs3);
  KCHECK(NT_SUCCESS(st3) && Vs3.EncSubmit == 2u && Vs3.EncReject == 2u,
    "after venc0 powers on (UpCount=1) counts stay steady: esc 0x%08lx EncSubmit %u EncReject %u (want 2/2)",
    st3, Vs3.EncSubmit, Vs3.EncReject);

  VidRigDown(&R);
  KmdCaseEnd();
}

// ---- 12. POWER_CYCLE 挂起窗口内提交到 F1 视频节点，Unsuspend 后唤醒回 F0 并清队 ---------------------------------------
// RkgPowerCycleTest 先 RkgVidRtpmSuspend（置 RtpmStopping=1），再等 CtlLock 最多 2 s；若期间有作业提交到 F1 节点，
//   vidRtpmWantOnCommon 必须留住 RtpmWantUp[K]（停止中不排工作项），这样被拒后的 RkgVidRtpmUnsuspend -> Kick 能把节点
//   带回 F0 并推动/结案队列里的作业，不再滞留到下一笔或超时 TDR；若是真停止/D3，RkgVidRtpmResync 会清掉 RtpmWantUp[K]。
static VOID TestPowerCycleSuspendWindowSubmitWakesOnUnsuspend(VOID)
{
  KmdCaseBegin("power cycle suspend-window F1 submit wakes on unsuspend");
  VID_RIG R;
  VidRigUp(&R, &g_VidDrv);
  PGPU_DEVICE Dev = R.Dev;
  RKG_VID_RTPM_COMP *C = &Dev->Vid.Rtpm.Comp[R.Comp];
  HANDLE h = VidCtxCreate(&R);
  KCHECK(h != NULL, "create video context before F1");

  VidRigOnDemand(&R);
  (VOID)kshim_work_run_all();
  ULONG pendBefore = kshim_work_pending();

  // 1) 进入 POWER_CYCLE 挂起窗口（RtpmStopping = 1）
  RkgVidRtpmSuspend(Dev);
  KCHECK(Dev->Vid.RtpmStopping == 1 && C->Cur == RKG_VID_RTPM_F1,
    "in suspend window: stopping %ld (want 1), F state %u (want F1)", Dev->Vid.RtpmStopping, C->Cur);

  // 2) 挂起窗口内向 F1 节点提交一帧开发板实测作业：作业入队（OPEN），不立即排工作项，但留住 RtpmWantUp
  NTSTATUS stSub = VidSubmit(&R, h, &k_vidFrameBoard, k_vidFrameBoard.Fence0);
  LONG depthDuring = Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].VidQueueDepth +
                     Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1].VidQueueDepth;
  KCHECK(NT_SUCCESS(stSub) && depthDuring == 1 && C->ArrivedInF1 == 1 &&
    kshim_work_pending() == pendBefore && Dev->Vid.RtpmWantUp[R.Comp] == 1,
    "submit during suspend keeps wantUp without queueing: st 0x%08lx, depth %ld (want 1), ArrivedInF1 %u (want 1), "
    "pending %lu (want %lu), wantUp %ld (want 1)",
    stSub, depthDuring, C->ArrivedInF1, kshim_work_pending(), pendBefore, Dev->Vid.RtpmWantUp[R.Comp]);

  // 3) POWER_CYCLE 被拒后调 RkgVidRtpmUnsuspend：清停止中、Kick 排工作项，工作项把节点带回 F0 并处置排着的作业
  RkgVidRtpmUnsuspend(Dev);
  KCHECK(Dev->Vid.RtpmStopping == 0 && kshim_work_pending() > pendBefore,
    "unsuspend kicks queued wake work item: stopping %ld (want 0), pending %lu (was %lu)",
    Dev->Vid.RtpmStopping, kshim_work_pending(), pendBefore);
  ULONG runs = kshim_work_run_all();
  LONG depthAfter = Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].VidQueueDepth +
                    Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1].VidQueueDepth;
  KCHECK(runs >= 1 && C->Cur == RKG_VID_RTPM_F0 &&
    Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].RtpmOff == 0 && Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1].RtpmOff == 0 &&
    Dev->Vid.RtpmWantUp[R.Comp] == 0 && depthAfter == 0,
    "after unsuspend work runs, node returns to F0 and queued job is no longer stranded: runs %lu, Cur %u (want F0), "
    "RtpmOff %ld/%ld (want 0/0), wantUp %ld (want 0), depth %ld (want 0)",
    runs, C->Cur, Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].RtpmOff, Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1].RtpmOff,
    Dev->Vid.RtpmWantUp[R.Comp], depthAfter);

  // 4) 真停止 / D3 路径：挂起窗口内留下的 RtpmWantUp 必须被 RkgVidRtpmResync 清零，后续 Kick 不会误唤醒
  VidRigOnDemand(&R);
  RkgVidRtpmSuspend(Dev);
  stSub = VidSubmit(&R, h, &k_vidFrameBoard, k_vidFrameBoard.Fence0 + 1u);
  KCHECK(NT_SUCCESS(stSub) && Dev->Vid.RtpmWantUp[R.Comp] == 1,
    "second suspend-window submit also records wantUp: st 0x%08lx, wantUp %ld", stSub, Dev->Vid.RtpmWantUp[R.Comp]);
  (VOID)RkgVidJobPurge(Dev, 0ull, TRUE, "stop device teardown");
  RkgVidRtpmResync(Dev);
  KCHECK(Dev->Vid.RtpmWantUp[R.Comp] == 0,
    "resync on stop/D3 clears preserved wantUp: got %ld (want 0)", Dev->Vid.RtpmWantUp[R.Comp]);

  VidRigDown(&R);
  KmdCaseEnd();
}

// ---- 14. VideoRtpm 缺省 2（不写注册表开关）：进出 F0、0xE08 回填 mode 2、与停设备/TDR 交错 -------------------------
// 不写 Parameters\VideoRtpm：RkgVidNodesSet 按缺省读到 mode 2，0xE08 VIDEO_STATE 回填 RtpmMode=2 与 RtpmIdleMs=100；
//   组件进 F1 → 作业唤醒进 F0 → 空闲计时器 100 ms 回到 F1 → TDR 期间拒绝 F1 且推迟 F0，TDR 结束 Kick 补上电 →
//   StopDevice（Suspend/Resync）置停止中并清待处理请求、不动硬件。
static VOID TestVideoRtpmDefaultOnStateMachine(VOID)
{
  KmdCaseBegin("VideoRtpm default-on (mode 2) state machine, stop and TDR interleave");
  PDRIVER_OBJECT SavedDrv = RkgDriverObject();
  RkgSetDriverObject(&g_VidDrv);
  KmdRegEnable(TRUE);
  KmdRegClear();                                     // 不写 VideoRtpm：走驱动缺省 2

  PGPU_DEVICE Dev = KmdDevAdd();
  KmdIfaceInstall(Dev);
  Dev->Iface.DxgkCbReserveGpuVirtualAddressRange = FakeReserveGpuVa;

  RkgVidInflightReset(Dev);
  RkgVidRtpmInit(Dev);
  RkgVidRstInit(Dev, (ULONG)RKG_VID_ENGINE_VDEC0);
  RkgLockAcquire(&Dev->CtlLock);
  RkgVidSwitchesRead(Dev);
  RkgVidNodesSet(Dev);
  RkgVidRtpmOnDemandArm(Dev);
  RkgVidRtpmIdleStart(Dev);
  RkgLockRelease(&Dev->CtlLock);

  // 1) 缺省态下 mode 为 2、Reported 为 0、组件 1 对应节点 1 且初始在 F1；0xE08 回填 RtpmMode=2、RtpmIdleMs=100
  rkgpu_video_state Vs;
  NTSTATUS stVs = VidCallVideoState(Dev, &Vs);
  KCHECK(NT_SUCCESS(stVs) && Dev->Vid.Rtpm.Mode == RKG_VID_RTPM_MODE_DRIVER &&
    Dev->Vid.Rtpm.Reported == 0u && Dev->Vid.Rtpm.Count >= 2u &&
    Dev->Vid.Rtpm.Comp[1].Node == RKG_VID_NODE_DECODE && Dev->Vid.Rtpm.Comp[1].Cur == RKG_VID_RTPM_F1 &&
    Vs.RtpmMode == RKG_VID_RTPM_MODE_DRIVER && Vs.RtpmIdleMs == RKG_VID_RTPM_IDLE_MS &&
    Vs.RtpmComps == Dev->Vid.Rtpm.Count && Vs.RtpmSeg[1].FState == RKG_VID_RTPM_F1,
    "default-on mode 2: st 0x%08lx, mode %u/%u (want 2/2), reported %u (want 0), idle %u (want 100), comp1 F%u",
    stVs, Dev->Vid.Rtpm.Mode, Vs.RtpmMode, Dev->Vid.Rtpm.Reported, Vs.RtpmIdleMs, Dev->Vid.Rtpm.Comp[1].Cur);

  // 2) 置 F0（与 VidRigNodeUp 同口径：本装置无 MMIO 窗口，Running 保持 FALSE）并经空闲计时器（100 ms）自动回 F1
  Dev->Vid.Rtpm.Comp[1].Cur = RKG_VID_RTPM_F0;
  InterlockedExchange(&Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].RtpmOff, 0);
  InterlockedExchange(&Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1].RtpmOff, 0);
  uint32_t tof1 = Dev->Vid.Rtpm.Comp[1].ToF1;
  RkgVidRtpmIdleEdge(Dev, RKG_VID_NODE_DECODE);
  kshim_clock_advance_us((ULONG64)RKG_VID_RTPM_IDLE_MS * 1000ull + 50000ull);
  (VOID)kshim_dpc_run_all();
  ULONG runs = kshim_work_run_all();
  KCHECK(runs >= 1u && Dev->Vid.Rtpm.Comp[1].Cur == RKG_VID_RTPM_F1 &&
    Dev->Vid.Rtpm.Comp[1].ToF1 == tof1 + 1u && Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].RtpmOff == 1,
    "default-on idle edge brings node 1 to F1: runs %lu, Cur %u (want F1), ToF1 %u (want %u), RtpmOff %ld",
    runs, Dev->Vid.Rtpm.Comp[1].Cur, Dev->Vid.Rtpm.Comp[1].ToF1, tof1 + 1u,
    Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].RtpmOff);

  // 3) TDR 交错：Tdr.Active=1 期间 F1 拒绝且 F0 推迟（保留 RtpmWantUp），TDR 结束 Kick 后回到 F0
  InterlockedExchange(&Dev->Eng->Tdr.Active, 1);
  (VOID)RkgVidRtpmWantOn(Dev, RKG_VID_NODE_DECODE);
  runs = kshim_work_run_all();
  KCHECK(runs >= 1u && Dev->Vid.Rtpm.Comp[1].Cur == RKG_VID_RTPM_F1 && Dev->Vid.RtpmWantUp[1] == 1,
    "TDR defers F1->F0 under default mode 2: runs %lu, Cur %u (want F1), wantUp %ld (want 1)",
    runs, Dev->Vid.Rtpm.Comp[1].Cur, Dev->Vid.RtpmWantUp[1]);
  KCHECK(Dev->Vid.RtpmSwitching == 0 && Dev->Vid.RtpmSwitchComp == -1,
    "vidRtpmEndSwitch clears the switch state after the TDR refusal: switching %ld (want 0), comp %ld (want -1)",
    Dev->Vid.RtpmSwitching, Dev->Vid.RtpmSwitchComp);
  InterlockedExchange(&Dev->Eng->Tdr.Active, 0);
  RkgVidRtpmKick(Dev);
  runs = kshim_work_run_all();
  KCHECK(runs >= 1u && Dev->Vid.Rtpm.Comp[1].Cur == RKG_VID_RTPM_F0 && Dev->Vid.RtpmWantUp[1] == 0,
    "post-TDR kick completes deferred F0 under default mode 2: runs %lu, Cur %u (want F0), wantUp %ld (want 0)",
    runs, Dev->Vid.Rtpm.Comp[1].Cur, Dev->Vid.RtpmWantUp[1]);

  // 4) TDR 期间从 F0 尝试空闲下电必须被拒（Refused 增加，留在 F0）
  uint32_t refBefore = Dev->Vid.Rtpm.Comp[1].Refused;
  InterlockedExchange(&Dev->Eng->Tdr.Active, 1);
  RkgVidRtpmIdleEdge(Dev, RKG_VID_NODE_DECODE);
  kshim_clock_advance_us((ULONG64)RKG_VID_RTPM_IDLE_MS * 1000ull + 50000ull);
  (VOID)kshim_dpc_run_all();
  runs = kshim_work_run_all();
  KCHECK(runs >= 1u && Dev->Vid.Rtpm.Comp[1].Cur == RKG_VID_RTPM_F0 &&
    Dev->Vid.Rtpm.Comp[1].Refused == refBefore + 1u,
    "TDR refuses idle F0->F1 under default mode 2: runs %lu, Cur %u (want F0), Refused %u (want %u)",
    runs, Dev->Vid.Rtpm.Comp[1].Cur, Dev->Vid.Rtpm.Comp[1].Refused, refBefore + 1u);
  InterlockedExchange(&Dev->Eng->Tdr.Active, 0);

  // 5) 停设备交错：F1 下排上电后立刻 Suspend，工作项不动硬件，Resync 清空请求
  RkgLockAcquire(&Dev->CtlLock);
  RkgVidRtpmOnDemandArm(Dev);
  RkgLockRelease(&Dev->CtlLock);
  (VOID)RkgVidRtpmWantOn(Dev, RKG_VID_NODE_DECODE);
  RkgVidRtpmSuspend(Dev);
  (VOID)kshim_work_run_all();
  KCHECK(Dev->Vid.Rtpm.Comp[1].Cur == RKG_VID_RTPM_F1 && Dev->Vid.RtpmStopping == 1,
    "stop device during wake keeps F1 untouched: Cur %u (want F1), stopping %ld (want 1)",
    Dev->Vid.Rtpm.Comp[1].Cur, Dev->Vid.RtpmStopping);
  RkgVidRtpmResync(Dev);
  KCHECK(Dev->Vid.Rtpm.Comp[1].Cur == RKG_VID_RTPM_F0 && Dev->Vid.RtpmWantUp[1] == 0 &&
    Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].RtpmOff == 0,
    "stop device resync clears state: Cur %u (want F0), wantUp %ld (want 0), RtpmOff %ld (want 0)",
    Dev->Vid.Rtpm.Comp[1].Cur, Dev->Vid.RtpmWantUp[1], Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].RtpmOff);

  RkgVidRstDone(Dev, (ULONG)RKG_VID_ENGINE_VDEC0);
  (VOID)RkgVidJobPurge(Dev, 0ull, TRUE, "default-on test teardown");
  RkgVidRtpmFree(Dev);
  KmdDevRemove(Dev);
  KmdRegClear();
  KmdRegEnable(FALSE);
  RkgSetDriverObject(SavedDrv);
  KmdCaseEnd();
}

// ---- 15. 按 IOVA 清 TLB 与下电链的锁序（A11.5）--------------------------------------------------------------------------
// 判据见 docs\video\iommu\shadow-tables\design.md 的"按 IOVA 清 TLB"：判定与写寄存器都在本引擎的 VidJobLock 内
//   （vmmu.c 的 RkgVidShadZapEng），下电链在关闭分页与下电之前经 RkgVidEngPowerDownStop 清本引擎的整队，清队列那段取的
//   是同一把锁（vdec.c 的 vidJobPurgeSel）、顺序上排在"清在运行"之后、"关闭分页"与"下电表"之前（video_hw.c 的
//   vidVdec0Down）。用例把"一个作业正在执行"摆出来（VidJobBusy = 1、单元在运行），然后用两个线程把一个交接钉死：
//   - ZAP 线程取 VidJobLock、按 vmmu.c 的同一组输入判定（YES）并写一行 TLB，然后**一直持锁**，直到主线程放行；
//   - 停单元线程在主线程放行之前就进入调用，它必然堵在那把锁上：此刻它还没返回、队列还没清（VidJobBusy 仍为 1）；
//   - 主线程放行之后两个线程先后返回：停单元返回、VidJobBusy 归 0，再在锁内判一次不是 YES、一笔寄存器都不写。
//   全程只看"谁在锁里"与两个标志，不看任何时长：判定的输入是设备的原子字段，交接的次序由 VidJobLock 保证，因此不随
//   机器快慢浮动（早先按"停单元那一段等了 40 ms 以上"断言的写法是错的：ZAP 线程放锁的时刻由它自己的循环决定，主线程
//   在等它之前还要做几笔日志格式化，慢到超过那一段时间时断言恒失败）。三例各建一台设备、各映射一次窗口，证明可重入。
//   队列是空的（这一例不建进程影子），因此本例按同一个键给"队首作业的影子"与"这份影子"；RkgVidShadZapPick 的六条规则
//   在 test\core\test_vid_mmu.c 的第 22 组逐条核过。TLB 的寄存器偏移取 RkgVidShadZapWrite（与 vmmu.c 同一份纯函数）。
typedef struct {
  PGPU_DEVICE      Dev;
  RKG_VID_JOB_ENG *E;
  volatile UCHAR  *Win;       // 组窗口（vdec0 的窗口映射）
  uint32_t         Off;       // TLB 一行的寄存器偏移（组基址 + 0x10）
  uint32_t         Iova;      // 写进那一行的 IOVA
  uint64_t         Key;       // 影子目录的物理地址：本例按同一个值给队首与这份影子
  volatile LONG    InLock;    // 1 = ZAP 线程已持锁、已判定（YES 时已写）
  volatile LONG    Release;   // 1 = 主线程放行：ZAP 线程可以放锁
  volatile LONG    Wrote;     // 1 = 写了 TLB 的那一行
  volatile LONG    StopIn;    // 1 = 停单元线程已进入调用（它下面的取锁会等 ZAP 放锁）
  volatile LONG    StopDone;  // 1 = 停单元线程已返回
  ULONG            Verdict;   // ZAP 线程持锁时算出的判定
  ULONG            Down;      // 停单元那一段的返回值（RKG_VID_DOWN_*）
} VID_ZAP_RACE;

// ZAP 线程：取锁 → 判定 → （YES 时）写一行 TLB → 置 InLock → 等主线程放行 → 放锁。等的是标志，不是时长；上限只用来
//   防挂（主线程提前失败时不让它一直持着锁），不参与断言
static VOID VidZapHoldThread(PVOID Ctx)
{
  VID_ZAP_RACE *C = (VID_ZAP_RACE *)Ctx;
  KIRQL         Irql;
  ULONG64       Limit;

  KeAcquireSpinLock(&C->E->VidJobLock, &Irql);
  C->Verdict = RkgVidShadZapPick((uint32_t)(InterlockedCompareExchange(&C->E->VidJobBusy, 0, 0) != 0), C->Key, C->Key,
                                 (uint32_t)(RkgVidEngRunning(C->Dev, (ULONG)RKG_VID_ENGINE_VDEC0) != FALSE),
                                 (uint32_t)(C->Win != NULL));
  if (C->Verdict == RKG_VID_SHAD_ZAP_YES) {
    WRITE_REGISTER_ULONG((volatile ULONG *)(C->Win + C->Off), C->Iova);
    InterlockedExchange(&C->Wrote, 1);
  }
  InterlockedExchange(&C->InLock, 1);
  Limit = kshim_os_ms() + 30000ull;
  while (InterlockedCompareExchange(&C->Release, 0, 0) == 0 && kshim_os_ms() < Limit) kshim_os_yield();
  KeReleaseSpinLock(&C->E->VidJobLock, Irql);
}

// 停单元线程：置 StopIn 之后再调 RkgVidEngPowerDownStop（它内部的 vidJobPurgeSel 取同一把 VidJobLock），返回之后置
//   StopDone。主线程在放行 ZAP 之前读 StopDone：为 0 就是"它此刻堵在 VidJobLock 上"，这由锁保证，不靠等一段时间
static VOID VidZapStopThread(PVOID Ctx)
{
  VID_ZAP_RACE *C = (VID_ZAP_RACE *)Ctx;

  InterlockedExchange(&C->StopIn, 1);
  C->Down = RkgVidEngPowerDownStop(C->Dev, (ULONG)RKG_VID_ENGINE_VDEC0, "mmu zap ordering test");
  InterlockedExchange(&C->StopDone, 1);
}

static VOID TestZapAfterDown(VOID)
{
  // 三遍：每遍是一例（建设备、映射窗口、走一遍交接、拆除）。kshim 的 MMIO 窗口在一例结束时撤销，因此一个窗口不能跨例
  //   复用；分开成三例同时也就证明了这一例可重入
  static const char *const kName[3] = {
    "mmu zap after the unit went down",
    "mmu zap after the unit went down (2 of 3)",
    "mmu zap after the unit went down (3 of 3)"
  };

  for (ULONG Round = 0; Round < 3u; Round++) {
    KmdCaseBegin(kName[Round]);
    VID_RIG R;
    VidRigUp(&R, &g_VidDrv);
    PGPU_DEVICE         Dev = R.Dev;
    RKG_VID_JOB_ENG    *E = &Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0];
    VID_ZAP_RACE        Z;
    uint32_t            Iova[1];
    RKG_VID_SHAD_ZAP_WR Wr;
    ULONG64             Limit;

    // vdec0 的窗口：资源识别在 kshim 里不做，自己映射一段（复位与停单元都要它已映射）
    Dev->Vid.Vdec0 = kshim_mmio_add("vdec0", RKG_VID_WIN_VDEC0_PHYS, RKG_VID_WIN_VDEC0_LEN, NULL, NULL, NULL);
    Dev->Vid.HaveWindow = TRUE;
    RkgVidJobInit(Dev);
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDEC0, TRUE);
    Iova[0] = 0x10200000u;                           // 清 TLB 的一行：影子里一页的 IOVA（本例只看写序）
    Wr = RkgVidShadZapWrite(&RkgVidMmuBankVdec0, Iova, 1u, 0u);
    KCHECK(Dev->Vid.Vdec0 != NULL && E->VidJobReady != 0 && Wr.Off == 0x710u &&
      RkgVidEngRunning(Dev, (ULONG)RKG_VID_ENGINE_VDEC0) != FALSE,
      "[%lu] vdec0 window %p, engine 0 queue ready %ld, TLB line at +0x%03x (want 0x710), the unit is running",
      Round, Dev->Vid.Vdec0, E->VidJobReady, Wr.Off);

    // "一个作业正在执行"：判定为 ZAP 的条件全都在（有在执行的作业、队首用的就是这份影子、单元在运行、窗口已映射）
    InterlockedExchange(&E->VidJobBusy, 1);
    RtlZeroMemory(&Z, sizeof Z);
    Z.Dev = Dev;
    Z.E = E;
    Z.Win = Dev->Vid.Vdec0;
    Z.Off = Wr.Off;
    Z.Iova = Iova[0];
    Z.Key = 0x44BF0000ull;
    kshim_mmio_trace_clear();
    PVOID thZap = kshim_thread_start(VidZapHoldThread, &Z);
    Limit = kshim_os_ms() + 30000ull;
    while (InterlockedCompareExchange(&Z.InLock, 0, 0) == 0 && kshim_os_ms() < Limit) kshim_os_yield();
    KCHECK(Z.Verdict == RKG_VID_SHAD_ZAP_YES && InterlockedCompareExchange(&Z.Wrote, 0, 0) == 1,
      "[%lu] the judgment inside VidJobLock is zap %u (want %u): the TLB line at 0x%03x is written with 0x%08x while the "
      "unit is powered and running, and that thread keeps the lock", Round, Z.Verdict, RKG_VID_SHAD_ZAP_YES, Z.Off, Z.Iova);

    // 下电链的次序：先清"在运行"（vidVdec0Down 的第 2 步），再停单元（第 3 步；之后才关闭分页与下电表）
    RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VDEC0, FALSE);
    ULONG atStop = kshim_mmio_trace_count();
    PVOID thStop = kshim_thread_start(VidZapStopThread, &Z);
    Limit = kshim_os_ms() + 30000ull;
    while (InterlockedCompareExchange(&Z.StopIn, 0, 0) == 0 && kshim_os_ms() < Limit) kshim_os_yield();
    // 停单元线程已进入调用，而 ZAP 线程还没放行：它只可能堵在 VidJobLock 上，队列也还没被清
    for (ULONG k = 0; k < 1000u; k++) kshim_os_yield();
    LONG stopDone = InterlockedCompareExchange(&Z.StopDone, 0, 0);
    LONG busyWhile = InterlockedCompareExchange(&E->VidJobBusy, 0, 0);
    KCHECK(InterlockedCompareExchange(&Z.StopIn, 0, 0) == 1 && stopDone == 0 && busyWhile == 1,
      "[%lu] the stop step is inside its call and blocked on VidJobLock: returned %ld (want 0, the zap still holds the "
      "lock), VidJobBusy %ld (want 1, the queue is not purged yet)", Round, stopDone, busyWhile);

    // 放行：ZAP 线程放锁（它的写早已完成），停单元线程随后拿到锁、清队、把 VidJobBusy 归 0
    InterlockedExchange(&Z.Release, 1);
    kshim_thread_join(thZap);
    kshim_thread_join(thStop);
    LONG busy = InterlockedCompareExchange(&E->VidJobBusy, 0, 0);
    LONG running = (RkgVidEngRunning(Dev, (ULONG)RKG_VID_ENGINE_VDEC0) != FALSE) ? 1 : 0;
    KCHECK(InterlockedCompareExchange(&Z.StopDone, 0, 0) == 1 && Z.Down == RKG_VID_DOWN_IDLE && busy == 0 && running == 0,
      "[%lu] after the zap released the lock: the stop step returned %lu (want idle %u), VidJobBusy %ld (want 0, the purge "
      "cleared it), the unit is running %ld (want 0)", Round, Z.Down, RKG_VID_DOWN_IDLE, busy, running);

    // 停单元之后在锁内再判一次（同一条 vmmu.c 的路径：判定 → 只有 YES 才写）：不是 YES，一笔寄存器都不写
    ULONG before = kshim_mmio_trace_count();
    ULONG after;
    KIRQL Irql;

    KeAcquireSpinLock(&E->VidJobLock, &Irql);
    after = RkgVidShadZapPick((uint32_t)(busy != 0), Z.Key, Z.Key, (uint32_t)running, 1u);
    if (after == RKG_VID_SHAD_ZAP_YES) {
      WRITE_REGISTER_ULONG((volatile ULONG *)(Z.Win + Z.Off), Z.Iova);
    }
    KeReleaseSpinLock(&E->VidJobLock, Irql);
    ULONG afterCnt = kshim_mmio_trace_count();
    LONG  first = kshim_mmio_find_write(RKG_VID_WIN_VDEC0_PHYS + Wr.Off, 0ull, 0ul);
    LONG  second = (first >= 0) ? kshim_mmio_find_write(RKG_VID_WIN_VDEC0_PHYS + Wr.Off, 0ull, (ULONG)first + 1ul) : -1;
    KCHECK(after != RKG_VID_SHAD_ZAP_YES && afterCnt == before,
      "[%lu] a judgment taken after the stop step is %u (want anything but zap %u) and writes nothing (%lu -> %lu "
      "register write(s) in the trace)", Round, after, RKG_VID_SHAD_ZAP_YES, before, afterCnt);
    KCHECK(first >= 0 && second < 0 && (ULONG)first < atStop,
      "[%lu] MMIO trace: the TLB line at pa 0x%08llx is written once (index %ld) and that write is before the stop step "
      "started (index %lu)", Round, RKG_VID_WIN_VDEC0_PHYS + Wr.Off, first, atStop);

    VidRigDown(&R);
    KCHECK(kshim_mem_outstanding() == 0, "[%lu] after the teardown: %lu pool or page block(s) outstanding (want 0)", Round,
      kshim_mem_outstanding());
    KmdCaseEnd();
  }
}

// =====================================================================================================================
// State assertions for video job pump, result rings, preemption answer, DDI preempt report,
// hwq reject gate and Escape engine dependency.
// =====================================================================================================================

// Minimal vdec0 IOMMU command/status model for the two group banks at +0x700 and +0x740.
static BOOLEAN VidT5Vdec0WinWr(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  ULONG Off = (ULONG)(Pa - RKG_VID_WIN_VDEC0_PHYS);
  ULONG Base;
  ULONG Reg;
  ULONG St;

  UNREFERENCED_PARAMETER(Ctx);
  UNREFERENCED_PARAMETER(Width);
  if (Off < 0x700u || Off >= 0x780u) return TRUE;
  Base = (Off < 0x740u) ? 0x700u : 0x740u;
  Reg = Off - Base;
  if (Reg != RKG_VID_MMU_COMMAND) return TRUE;
  St = kshim_mmio_peek32(RKG_VID_WIN_VDEC0_PHYS + (ULONG64)(Base + RKG_VID_MMU_STATUS));
  switch ((uint32_t)Value) {
  case RKG_VID_MMU_CMD_ON:        St |= RKG_VID_MMU_ST_PAGING; break;
  case RKG_VID_MMU_CMD_OFF:       St &= ~RKG_VID_MMU_ST_PAGING; break;
  case RKG_VID_MMU_CMD_STALL:     St |= RKG_VID_MMU_ST_STALL; break;
  case RKG_VID_MMU_CMD_UNSTALL:   St &= ~RKG_VID_MMU_ST_STALL; break;
  case RKG_VID_MMU_CMD_FLT_DONE:  St &= ~RKG_VID_MMU_ST_FAULT; break;
  case RKG_VID_MMU_CMD_FORCE_RST: St = 0u; break;
  default: break;
  }
  kshim_mmio_poke32(RKG_VID_WIN_VDEC0_PHYS + (ULONG64)(Base + RKG_VID_MMU_STATUS), St);
  return FALSE;
}

static volatile UCHAR *VidT5AddVdec0Win(PGPU_DEVICE Dev)
{
  volatile UCHAR *Win = kshim_mmio_add("vdec0", RKG_VID_WIN_VDEC0_PHYS, RKG_VID_WIN_VDEC0_LEN, NULL, VidT5Vdec0WinWr, NULL);
  Dev->Vid.Vdec0 = Win;
  Dev->Vid.Vdec0Phys.QuadPart = (LONGLONG)RKG_VID_WIN_VDEC0_PHYS;
  Dev->Vid.Vdec0Len = RKG_VID_WIN_VDEC0_LEN;
  Dev->Vid.HaveWindow = TRUE;
  return Win;
}

// Leave node 1 with vdec0 as its only engine so the job pump and preemption answer take the single-engine paths.
static VOID VidT5SingleDecodeNode(VID_RIG *R)
{
  PGPU_DEVICE Dev = R->Dev;

  Dev->Vid.Unit[RKG_VID_UNIT_VDEC1].Enable = 0u;
  RkgLockAcquire(&Dev->CtlLock);
  RkgVidNodesSet(Dev);
  RkgLockRelease(&Dev->CtlLock);
  R->Comp = MAXULONG;
  for (ULONG k = 0; k < Dev->Vid.Rtpm.Count; k++) {
    if (Dev->Vid.Rtpm.Comp[k].Node == RKG_VID_NODE_DECODE) R->Comp = k;
  }
}

static NTSTATUS VidT5SubmitDecSeq(VID_RIG *R, HANDLE hCtx, const VID_FRAME *F, UINT Fence, uint64_t UserSeq)
{
  static RKG_VID_SUB_DEC_PRIV priv;
  PGPU_DEVICE Dev = R->Dev;
  DXGKARG_SUBMITCOMMANDVIRTUAL a;

  VidShadMapFrame(R, F);
  RtlZeroMemory(&priv, sizeof priv);
  priv.Table.Magic = RKG_VID_SUB_PRIV_MAGIC;
  priv.Table.Version = RKG_VID_SUB_PRIV_VERSION;
  priv.Table.Unit = RKG_VID_SUB_UNIT_VDPU381;
  priv.Table.Format = F->Format;
  priv.Table.Count = F->Count;
  if (F->Count != 0u) RtlCopyMemory(priv.Table.Entry, F->Ent, F->Count * sizeof priv.Table.Entry[0]);
  priv.UserSeq = UserSeq;
  RtlZeroMemory(&a, sizeof a);
  a.hContext = hCtx;
  a.DmaBufferVirtualAddress = BOARD_RESV_START + RKG_RESV_SIZE;
  a.DmaBufferSize = F->DmaBytes;
  a.pDmaBufferPrivateData = &priv;
  a.DmaBufferPrivateDataSize = sizeof priv;
  a.DmaBufferUmdPrivateDataSize = sizeof priv;
  a.SubmissionFenceId = Fence;
  return RkgDxgkSubmitCommandVirtual(Dev, &a);
}

static VOID VidT5CompleteVdec0Job(PGPU_DEVICE Dev, LONG StatusWord)
{
  InterlockedExchange(&Dev->Vid.IrqPendVdec0, StatusWord);
  RkgVidJobDpc(Dev);
}

static RKG_VID_ENC_RES_RING *VidT5FindRing(PGPU_DEVICE Dev, PRKG_CONTEXT Ctx, uint32_t Kind)
{
  PLIST_ENTRY L;

  for (L = Dev->Vid.EncRes.Rings.Flink; L != &Dev->Vid.EncRes.Rings; L = L->Flink) {
    RKG_VID_ENC_RES_RING *Ring = CONTAINING_RECORD(L, RKG_VID_ENC_RES_RING, Link);

    if (Ring->Ctx == (PVOID)Ctx && Ring->Kind == Kind) {
      return Ring;
    }
  }
  return NULL;
}

static VOID TestVideoJobPumpResetResume(VOID)
{
  VID_RIG R;
  PGPU_DEVICE Dev;
  RKG_VID_JOB_ENG *E;
  HANDLE hCtx;
  volatile UCHAR *Win;
  RKG_VID_JOB_STEP StStart;
  RKG_VID_JOB_STEP StIrq;
  RKG_VID_JOB_STEP StUser;
  UINT LastIndex;
  LONG RefBefore;
  ULONG64 PaStart;
  NTSTATUS st1, st2, st3;
  ULONG64 Pa;

  KmdCaseBegin("video job pump: queued -> in flight, reset gate, resume, broken reject");
  VidRigUp(&R, &g_VidDrv);
  VidT5SingleDecodeNode(&R);
  Dev = R.Dev;
  Win = VidT5AddVdec0Win(Dev);
  hCtx = VidCtxCreate(&R);
  E = &Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0];
  Pa = RKG_VID_WIN_VDEC0_PHYS;
  KCHECK(Win != NULL && hCtx != NULL && Dev->Vid.Unit[RKG_VID_UNIT_VDEC1].Enable == 0u,
    "single decode node rig ready: window %p, hContext %p, vdec1 Enable %lu", (PVOID)Win, hCtx,
    Dev->Vid.Unit[RKG_VID_UNIT_VDEC1].Enable);

  LastIndex = RkgVidJobSteps(&RkgVidJobVdec0, k_vidFrameBoard.Count) - 1u;
  (VOID)RkgVidJobStep(&RkgVidJobVdec0, LastIndex, k_vidFrameBoard.Ent, k_vidFrameBoard.Count, &StStart);
  (VOID)RkgVidJobStep(&RkgVidJobVdec0, 0u, k_vidFrameBoard.Ent, k_vidFrameBoard.Count, &StIrq);
  (VOID)RkgVidJobStep(&RkgVidJobVdec0, RKG_VID_JOB_FIXED + 1u, k_vidFrameBoard.Ent, k_vidFrameBoard.Count, &StUser);
  PaStart = Pa + (ULONG64)StStart.Off;
  KCHECK(StStart.Off == (RKG_VID_JOB_WIN + RKG_VID_JOB_REG_START) && StStart.Val == RKG_VID_JOB_START_VAL &&
    StUser.Val == k_vidFrameBoard.Ent[1].Value,
    "expected start step [0x%x] <- 0x%x and user step [0x%x] <- 0x%x", StStart.Off, StStart.Val, StUser.Off, StUser.Val);

  kshim_mmio_trace_clear();
  st1 = VidSubmit(&R, hCtx, &k_vidFrameBoard, k_vidFrameBoard.Fence0);
  KCHECK(NT_SUCCESS(st1) && E->VidSubmitOk == 1 && E->VidQueueDepth == 1 && E->VidJobStart == 1 &&
    E->VidJobBusy == 1 && E->VidJobDone == 0 && E->VidReportHold == 0 && E->VidRstT0 != 0ull,
    "first submit status 0x%08lx, ok %ld, depth %ld, start %ld, busy %ld, done %ld, hold %ld, RstT0 %llu",
    st1, E->VidSubmitOk, E->VidQueueDepth, E->VidJobStart, E->VidJobBusy, E->VidJobDone, E->VidReportHold,
    (unsigned long long)E->VidRstT0);
  {
    LONG a = kshim_mmio_find_write(PaStart, 0xFFFFFFFFull, 0ul);
    LONG b = kshim_mmio_find_write(Pa + StIrq.Off, 0xFFFFFFFFull, 0ul);
    LONG c = kshim_mmio_find_write(Pa + StUser.Off, 0xFFFFFFFFull, 0ul);
    const KSHIM_MMIO_EVENT *evS = (a >= 0) ? kshim_mmio_trace_at((ULONG)a) : NULL;
    const KSHIM_MMIO_EVENT *evI = (b >= 0) ? kshim_mmio_trace_at((ULONG)b) : NULL;
    const KSHIM_MMIO_EVENT *evU = (c >= 0) ? kshim_mmio_trace_at((ULONG)c) : NULL;
    KCHECK(evS != NULL && evS->Value == StStart.Val && evI != NULL && evI->Value == StIrq.Val &&
      evU != NULL && evU->Value == StUser.Val,
      "MMIO start write @%ld=0x%llx (want 0x%x), irq write @%ld=0x%llx (want 0x%x), user write @%ld=0x%llx (want 0x%x)",
      a, evS ? (unsigned long long)evS->Value : 0ull, StStart.Val, b,
      evI ? (unsigned long long)evI->Value : 0ull, StIrq.Val, c, evU ? (unsigned long long)evU->Value : 0ull, StUser.Val);
  }

  st2 = VidSubmit(&R, hCtx, &k_vidFrameBoard, k_vidFrameBoard.Fence0 + 1u);
  KCHECK(NT_SUCCESS(st2) && E->VidQueueDepth == 2 && E->VidJobStart == 1 && E->VidJobBusy == 1,
    "second submit while first is in flight: status 0x%08lx, depth %ld (want 2), start %ld (want 1), busy %ld (want 1)",
    st2, E->VidQueueDepth, E->VidJobStart, E->VidJobBusy);

  // Resetting engine: finishing the head job calls the pump, which must not start the queued job.
  InterlockedExchange(&E->VidResetAsk, 1);
  kshim_mmio_trace_clear();
  VidT5CompleteVdec0Job(Dev, (LONG)RKG_VID_JOB_ST_DONE);
  KCHECK(E->VidJobDone == 1 && E->VidQueueDepth == 1 && E->VidJobStart == 1 && E->VidJobBusy == 0 &&
    E->VidRstT0 == 0ull && kshim_mmio_find_write(PaStart, 0xFFFFFFFFull, 0ul) < 0,
    "job done while resetting: done %ld (want 1), depth %ld (want 1), start %ld (want 1), busy %ld (want 0), "
    "RstT0 %llu (want 0), start writes %ld (want none)",
    E->VidJobDone, E->VidQueueDepth, E->VidJobStart, E->VidJobBusy, (unsigned long long)E->VidRstT0,
    kshim_mmio_find_write(PaStart, 0xFFFFFFFFull, 0ul));
  RkgVidJobResume(Dev, (ULONG)RKG_VID_ENGINE_VDEC0);
  KCHECK(E->VidJobStart == 1 && E->VidQueueDepth == 1 && E->VidJobBusy == 0,
    "resume while reset is still requested does not start the queued job: start %ld, depth %ld, busy %ld",
    E->VidJobStart, E->VidQueueDepth, E->VidJobBusy);

  InterlockedExchange(&E->VidResetAsk, 0);
  kshim_mmio_trace_clear();
  RkgVidJobResume(Dev, (ULONG)RKG_VID_ENGINE_VDEC0);
  {
    LONG a = kshim_mmio_find_write(PaStart, 0xFFFFFFFFull, 0ul);
    const KSHIM_MMIO_EVENT *evS = (a >= 0) ? kshim_mmio_trace_at((ULONG)a) : NULL;
    KCHECK(E->VidJobStart == 2 && E->VidQueueDepth == 1 && E->VidJobBusy == 1 && E->VidRstT0 != 0ull &&
      evS != NULL && evS->Value == StStart.Val,
      "resume after clearing reset starts the suspended job: start %ld (want 2), depth %ld (want 1), busy %ld (want 1), "
      "RstT0 %llu (want non-zero), start write @%ld=0x%llx",
      E->VidJobStart, E->VidQueueDepth, E->VidJobBusy, (unsigned long long)E->VidRstT0, a,
      evS ? (unsigned long long)evS->Value : 0ull);
  }
  VidT5CompleteVdec0Job(Dev, (LONG)RKG_VID_JOB_ST_DONE);
  KCHECK(E->VidJobDone == 2 && E->VidQueueDepth == 0 && E->VidJobBusy == 0 && E->VidRstT0 == 0ull,
    "second job completes: done %ld (want 2), depth %ld (want 0), busy %ld (want 0), RstT0 %llu",
    E->VidJobDone, E->VidQueueDepth, E->VidJobBusy, (unsigned long long)E->VidRstT0);

  // Broken unit: vidEngBroken is TRUE through the engine state, pump refuses the new job and counts the reason.
  RefBefore = E->VidRefused[RKG_VID_JOB_GO_BROKEN];
  Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].State = RKG_VID_ST_BROKEN;
  kshim_mmio_trace_clear();
  st3 = VidSubmit(&R, hCtx, &k_vidFrameBoard, k_vidFrameBoard.Fence0 + 2u);
  KCHECK(NT_SUCCESS(st3) && Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].State == RKG_VID_ST_BROKEN &&
    E->VidRefused[RKG_VID_JOB_GO_BROKEN] == RefBefore + 1 && E->VidQueueDepth == 1 && E->VidJobStart == 2 &&
    E->VidJobBusy == 0 && kshim_mmio_find_write(PaStart, 0xFFFFFFFFull, 0ul) < 0,
    "broken unit submit status 0x%08lx, refused[broken] %ld (want %ld), depth %ld (want 1), start %ld (want 2), "
    "busy %ld (want 0), start writes %ld (want none)",
    st3, E->VidRefused[RKG_VID_JOB_GO_BROKEN], RefBefore + 1, E->VidQueueDepth, E->VidJobStart, E->VidJobBusy,
    kshim_mmio_find_write(PaStart, 0xFFFFFFFFull, 0ul));
  RkgVidJobResume(Dev, (ULONG)RKG_VID_ENGINE_VDEC0);
  KCHECK(E->VidRefused[RKG_VID_JOB_GO_BROKEN] == RefBefore + 2 && E->VidJobStart == 2 && E->VidJobBusy == 0,
    "resume on broken unit still refuses: refused[broken] %ld (want %ld), start %ld (want 2), busy %ld (want 0)",
    E->VidRefused[RKG_VID_JOB_GO_BROKEN], RefBefore + 2, E->VidJobStart, E->VidJobBusy);

  VidRigDown(&R);
  KmdCaseEnd();
}

static VOID TestVideoJobPreemptAnswer(VOID)
{
  VID_RIG R;
  PGPU_DEVICE Dev;
  RKG_VID_JOB_ENG *E;
  HANDLE hCtx;
  DXGKARG_PREEMPTCOMMAND pre;
  NTSTATUS st, stp;
  ULONG n0, n1;
  UINT nPreempt = 0u;
  UINT preemptFence = 0u;
  UINT preemptNode = 0xFFFFFFFFu;
  UINT preemptLast = 0xFFFFFFFFu;
  ULONG i;

  KmdCaseBegin("video job preemption answer: busy waits, finish drops queued and reports DMA_PREEMPTED");
  VidRigUp(&R, &g_VidDrv);
  VidT5SingleDecodeNode(&R);
  Dev = R.Dev;
  (VOID)VidT5AddVdec0Win(Dev);
  hCtx = VidCtxCreate(&R);
  E = &Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0];
  st = VidSubmit(&R, hCtx, &k_vidFrameBoard, k_vidFrameBoard.Fence0);
  stp = VidSubmit(&R, hCtx, &k_vidFrameBoard, k_vidFrameBoard.Fence0 + 1u);
  KCHECK(NT_SUCCESS(st) && NT_SUCCESS(stp) && E->VidJobStart == 1 && E->VidQueueDepth == 2 && E->VidJobBusy == 1,
    "in-flight head and one queued job: submit 0x%08lx/0x%08lx, start %ld, depth %ld, busy %ld",
    st, stp, E->VidJobStart, E->VidQueueDepth, E->VidJobBusy);

  n0 = KmdNotifyCount();
  RtlZeroMemory(&pre, sizeof pre);
  pre.NodeOrdinal = RKG_VID_NODE_DECODE;
  pre.EngineOrdinal = 0u;
  pre.PreemptionFenceId = 0x12345u;
  stp = RkgDxgkPreemptCommand(Dev, &pre);
  KCHECK(NT_SUCCESS(stp) && E->VidPreemptAsk == 1 && E->VidPreemptFence == (LONG)0x12345u &&
    E->VidPreemptDone == 0 && E->VidJobBusy == 1 && E->VidJobStart == 1 && E->VidQueueDepth == 2 &&
    KmdNotifyCount() == n0,
    "preempt request with busy head: status 0x%08lx, ask %ld (want 1), fence %ld (want %u), done %ld (want 0), "
    "busy %ld, start %ld, depth %ld, notifications %lu (want %lu)",
    stp, E->VidPreemptAsk, E->VidPreemptFence, 0x12345u, E->VidPreemptDone, E->VidJobBusy, E->VidJobStart,
    E->VidQueueDepth, KmdNotifyCount(), n0);

  VidT5CompleteVdec0Job(Dev, (LONG)RKG_VID_JOB_ST_DONE);
  n1 = KmdNotifyCount();
  for (i = n0; i < n1; i++) {
    const DXGKARGCB_NOTIFY_INTERRUPT_DATA *d = KmdNotifyAt(i);
    if (d != NULL && d->InterruptType == DXGK_INTERRUPT_DMA_PREEMPTED) {
      nPreempt++;
      preemptNode = d->DmaPreempted.NodeOrdinal;
      preemptFence = d->DmaPreempted.PreemptionFenceId;
      preemptLast = d->DmaPreempted.LastCompletedFenceId;
    }
  }
  KCHECK(E->VidJobDone == 1 && E->VidPreemptDone == 1 && E->VidPreemptDropped == 1 && E->VidPreemptAsk == 0 &&
    E->VidPreemptFence == 0 && E->VidQueueDepth == 0 && E->VidJobStart == 1 && E->VidJobBusy == 0,
    "after head finishes the queued job is dropped and preemption answered: done %ld (want 1), preempt done %ld "
    "(want 1), dropped %ld (want 1), ask %ld (want 0), fence %ld (want 0), depth %ld (want 0), start %ld (want 1), "
    "busy %ld (want 0)", E->VidJobDone, E->VidPreemptDone, E->VidPreemptDropped, E->VidPreemptAsk,
    E->VidPreemptFence, E->VidQueueDepth, E->VidJobStart, E->VidJobBusy);
  KCHECK(nPreempt == 1u && preemptNode == RKG_VID_NODE_DECODE && preemptFence == 0x12345u &&
    preemptLast == k_vidFrameBoard.Fence0,
    "DMA_PREEMPTED notification count %u (want 1), node %u (want %u), fence 0x%x (want 0x12345), last completed %u "
    "(want %u)", nPreempt, preemptNode, (UINT)RKG_VID_NODE_DECODE, preemptFence, preemptLast, k_vidFrameBoard.Fence0);

  VidRigDown(&R);
  KmdCaseEnd();
}

static VOID TestVideoDecResultRing(VOID)
{
  VID_RIG R;
  PGPU_DEVICE Dev;
  PRKG_CONTEXT Ctx;
  HANDLE hCtx;
  RKG_VID_ENC_RES_RING *DecRing;
  RKG_VID_ENC_RES_RING *EncRing;
  rkgpu_video_dec_result DecItem;
  rkgpu_video_dec_result DecOut;
  rkgpu_video_enc_result EncItem;
  rkgpu_video_enc_result EncOut;
  uint32_t raw[RKGPU_VENC_RAW_COUNT];
  NTSTATUS st1, st2;
  ULONG64 seq1 = 0x1122334455ull;
  ULONG64 seq2 = 0x1122334466ull;
  LONG put0, over0, drops0;
  uint32_t i;

  KmdCaseBegin("video result ring: vidEngDecResultPut, multiple seqno and overwrite boundary");
  VidRigUp(&R, &g_VidDrv);
  VidT5SingleDecodeNode(&R);
  Dev = R.Dev;
  (VOID)VidT5AddVdec0Win(Dev);
  hCtx = VidCtxCreate(&R);
  Ctx = (PRKG_CONTEXT)hCtx;
  KCHECK(Ctx != NULL && hCtx != NULL, "decode context %p (handle %p)", (PVOID)Ctx, hCtx);

  st1 = VidT5SubmitDecSeq(&R, hCtx, &k_vidFrameBoard, 501u, seq1);
  VidT5CompleteVdec0Job(Dev, (LONG)RKG_VID_JOB_ST_DONE);
  st2 = VidT5SubmitDecSeq(&R, hCtx, &k_vidFrameBoard, 502u, seq2);
  VidT5CompleteVdec0Job(Dev, (LONG)RKG_VID_JOB_ST_DONE);
  RtlZeroMemory(&DecOut, sizeof DecOut);
  uint32_t got1 = RkgVidDecResGet(Dev, Ctx, seq1, &DecOut);
  KCHECK(NT_SUCCESS(st1) && NT_SUCCESS(st2) && got1 != 0u && DecOut.Found == 1u && DecOut.UserSeq == seq1 &&
    DecOut.Fence == 501u && DecOut.Verdict == RKG_VID_JOB_DONE && DecOut.Status == RKG_VID_JOB_ST_DONE &&
    DecOut.MmuStatus == 0u && DecOut.ReadOk == 1u && DecOut.Size == (uint32_t)sizeof(DecOut) &&
    DecOut.Version == RKGPU_VIDEO_DEC_RESULT_VERSION,
    "vidEngDecResultPut/get seq1: status 0x%08lx/0x%08lx, got %u, found %u, seq 0x%llx (want 0x%llx), fence %u (want 501), "
    "verdict %u (want 1), status %u (want %u), mmu %u (want 0), readOk %u (want 1), size %u version %u",
    st1, st2, got1, DecOut.Found, (unsigned long long)DecOut.UserSeq, (unsigned long long)seq1, DecOut.Fence,
    DecOut.Verdict, DecOut.Status, (uint32_t)RKG_VID_JOB_ST_DONE, DecOut.MmuStatus, DecOut.ReadOk, DecOut.Size,
    DecOut.Version);
  RtlZeroMemory(&DecOut, sizeof DecOut);
  uint32_t got2 = RkgVidDecResGet(Dev, Ctx, seq2, &DecOut);
  KCHECK(got2 != 0u && DecOut.Found == 1u && DecOut.UserSeq == seq2 && DecOut.Fence == 502u &&
    DecOut.Verdict == RKG_VID_JOB_DONE && DecOut.Status == RKG_VID_JOB_ST_DONE && DecOut.ReadOk == 1u,
    "vidEngDecResultPut/get seq2: got %u, found %u, seq 0x%llx, fence %u, verdict %u, status %u, readOk %u",
    got2, DecOut.Found, (unsigned long long)DecOut.UserSeq, DecOut.Fence, DecOut.Verdict, DecOut.Status, DecOut.ReadOk);
  RtlZeroMemory(&DecOut, sizeof DecOut);
  uint32_t miss = RkgVidDecResGet(Dev, Ctx, 0x1122334477ull, &DecOut);
  KCHECK(miss == 0u && DecOut.Found == 0u, "absent decode seq returns %u, found %u (want 0/0)", miss, DecOut.Found);

  DecRing = VidT5FindRing(Dev, Ctx, RKG_VID_RES_KIND_DEC);
  KCHECK(DecRing != NULL && DecRing->RingSeq != 0ull,
    "decode result ring attached: ring %p, RingSeq %llu", (PVOID)DecRing,
    DecRing ? (unsigned long long)DecRing->RingSeq : 0ull);

  // Direct vidResFind/RingPut coverage: fill the 16-entry decode ring and cross the overwrite boundary.
  if (DecRing != NULL) {
    put0 = Dev->Vid.EncRes.Put;
    over0 = Dev->Vid.EncRes.Overwrites;
    drops0 = Dev->Vid.EncRes.Drops;
    for (i = 0u; i < 20u; i++) {
      uint64_t s = 1000ull + (uint64_t)i;
      RtlZeroMemory(&DecItem, sizeof DecItem);
      RkgpuVdecResultFill(&DecItem, 100u + i, 1u + (i % 4u), 1u, 0xA000u + i, 0xB000u + i);
      RkgVidDecResPut(Dev, Ctx, DecRing->VmSeq, DecRing->RingSeq, s, &DecItem);
    }
    KCHECK(DecRing->Head == 6u && DecRing->Count == 16u && Dev->Vid.EncRes.Put == put0 + 20 &&
      Dev->Vid.EncRes.Overwrites == over0 + 6,
      "decode ring after 20 puts: Head %u (want 6), Count %u (want 16), Put %ld (want %ld), Overwrites %ld (want %ld)",
      DecRing->Head, DecRing->Count, Dev->Vid.EncRes.Put, put0 + 20, Dev->Vid.EncRes.Overwrites, over0 + 6);
    RtlZeroMemory(&DecOut, sizeof DecOut);
    uint32_t gNew = RkgVidDecResGet(Dev, Ctx, 1019ull, &DecOut);
    KCHECK(gNew != 0u && DecOut.Found == 1u && DecOut.Fence == 119u && DecOut.Verdict == 1u + (19u % 4u) &&
      DecOut.Status == 0xA000u + 19u && DecOut.MmuStatus == 0xB000u + 19u && DecOut.ReadOk == 1u &&
      DecOut.UserSeq == 1019ull,
      "decode get newest 1019: got %u, found %u, fence %u (want 119), verdict %u (want %u), status 0x%x (want 0x%x), "
      "mmu 0x%x (want 0x%x), readOk %u", gNew, DecOut.Found, DecOut.Fence, DecOut.Verdict, 1u + (19u % 4u),
      DecOut.Status, 0xA000u + 19u, DecOut.MmuStatus, 0xB000u + 19u, DecOut.ReadOk);
    RtlZeroMemory(&DecOut, sizeof DecOut);
    uint32_t gOld = RkgVidDecResGet(Dev, Ctx, 1004ull, &DecOut);
    KCHECK(gOld != 0u && DecOut.Found == 1u && DecOut.Fence == 104u && DecOut.Status == 0xA000u + 4u &&
      DecOut.MmuStatus == 0xB000u + 4u && DecOut.UserSeq == 1004ull,
      "decode get oldest retained 1004: got %u, found %u, fence %u (want 104), status 0x%x (want 0x%x), mmu 0x%x (want 0x%x)",
      gOld, DecOut.Found, DecOut.Fence, DecOut.Status, 0xA000u + 4u, DecOut.MmuStatus, 0xB000u + 4u);
    RtlZeroMemory(&DecOut, sizeof DecOut);
    uint32_t gOver = RkgVidDecResGet(Dev, Ctx, 1003ull, &DecOut);
    KCHECK(gOver == 0u && DecOut.Found == 0u && RkgVidDecResGet(Dev, Ctx, 0xDEADull, &DecOut) == 0u &&
      DecOut.Found == 0u,
      "overwritten 1003 and absent 0xDEAD both return 0/found=0: got %u found %u", gOver, DecOut.Found);
    // vidResFind must reject a mismatched RingSeq (drop counted, ring unchanged).
    put0 = Dev->Vid.EncRes.Put;
    drops0 = Dev->Vid.EncRes.Drops;
    RtlZeroMemory(&DecItem, sizeof DecItem);
    RkgpuVdecResultFill(&DecItem, 999u, 1u, 1u, 1u, 2u);
    RkgVidDecResPut(Dev, Ctx, DecRing->VmSeq, DecRing->RingSeq + 0x55ull, 77777ull, &DecItem);
    KCHECK(Dev->Vid.EncRes.Put == put0 && Dev->Vid.EncRes.Drops == drops0 + 1 &&
      RkgVidDecResGet(Dev, Ctx, 77777ull, &DecOut) == 0u,
      "wrong RingSeq is dropped: Put %ld (want %ld), Drops %ld (want %ld), lookup %u (want 0)",
      Dev->Vid.EncRes.Put, put0, Dev->Vid.EncRes.Drops, drops0 + 1, RkgVidDecResGet(Dev, Ctx, 77777ull, &DecOut));
  }

  // Encode ring: attach a second ring kind to the same context, fill across the 16-entry boundary.
  NTSTATUS ast = RkgVidEncResAttach(Dev, Ctx, RKG_VID_RES_KIND_ENC);
  EncRing = VidT5FindRing(Dev, Ctx, RKG_VID_RES_KIND_ENC);
  KCHECK(NT_SUCCESS(ast) && EncRing != NULL && EncRing->Kind == RKG_VID_RES_KIND_ENC && EncRing->RingSeq != 0ull,
    "encode ring attach status 0x%08lx, ring %p, kind %u, RingSeq %llu", ast, (PVOID)EncRing,
    EncRing ? EncRing->Kind : 0u, EncRing ? (unsigned long long)EncRing->RingSeq : 0ull);
  if (EncRing != NULL) {
    put0 = Dev->Vid.EncRes.Put;
    over0 = Dev->Vid.EncRes.Overwrites;
    for (i = 0u; i < 17u; i++) {
      uint32_t k;
      for (k = 0u; k < RKGPU_VENC_RAW_COUNT; k++) raw[k] = 0x3000u + i * 0x20u + k;
      RtlZeroMemory(&EncItem, sizeof EncItem);
      RkgpuVencResultFill(&EncItem, 200u + i, 1u, 1u, raw);
      RkgVidEncResPut(Dev, Ctx, EncRing->VmSeq, EncRing->RingSeq, 2000ull + (uint64_t)i, &EncItem);
    }
    KCHECK(EncRing->Head == 1u && EncRing->Count == 16u && Dev->Vid.EncRes.Put == put0 + 17 &&
      Dev->Vid.EncRes.Overwrites == over0 + 1,
      "encode ring after 17 puts: Head %u (want 1), Count %u (want 16), Put %ld (want %ld), Overwrites %ld (want %ld)",
      EncRing->Head, EncRing->Count, Dev->Vid.EncRes.Put, put0 + 17, Dev->Vid.EncRes.Overwrites, over0 + 1);
    RtlZeroMemory(&EncOut, sizeof EncOut);
    uint32_t eNew = RkgVidEncResGet(Dev, Ctx, 2016ull, &EncOut);
    KCHECK(eNew != 0u && EncOut.UserSeq == 2016ull && EncOut.Fence == 216u && EncOut.Verdict == 1u &&
      EncOut.Status == 0x3000u + 16u * 0x20u && EncOut.BsBytes == 0x3000u + 16u * 0x20u + 1u &&
      EncOut.Slices == 0x3000u + 16u * 0x20u + 8u && EncOut.ReadOk == 1u,
      "encode get newest 2016: got %u, seq %llu, fence %u (want 216), verdict %u, status 0x%x, bsBytes 0x%x, slices 0x%x",
      eNew, (unsigned long long)EncOut.UserSeq, EncOut.Fence, EncOut.Verdict, EncOut.Status, EncOut.BsBytes,
      EncOut.Slices);
    RtlZeroMemory(&EncOut, sizeof EncOut);
    uint32_t eOld = RkgVidEncResGet(Dev, Ctx, 2001ull, &EncOut);
    KCHECK(eOld != 0u && EncOut.UserSeq == 2001ull && EncOut.Fence == 201u && EncOut.Status == 0x3000u + 1u * 0x20u &&
      EncOut.ReadOk == 1u,
      "encode get oldest retained 2001: got %u, seq %llu, fence %u (want 201), status 0x%x (want 0x%x), readOk %u",
      eOld, (unsigned long long)EncOut.UserSeq, EncOut.Fence, EncOut.Status, 0x3000u + 1u * 0x20u, EncOut.ReadOk);
    RtlZeroMemory(&EncOut, sizeof EncOut);
    uint32_t eOver = RkgVidEncResGet(Dev, Ctx, 2000ull, &EncOut);
    KCHECK(eOver == 0u && RkgVidEncResGet(Dev, Ctx, 9999ull, &EncOut) == 0u,
      "overwritten 2000 and absent 9999 return 0: got %u", eOver);
  }
  LONG detBefore = Dev->Vid.EncRes.Detached;
  RkgVidEncResDetach(Dev, Ctx);
  RkgVidEncResDetach(Dev, Ctx);
  KCHECK(Dev->Vid.EncRes.Detached == detBefore + 2,
    "two rings detached: Detached %ld (want %ld)", Dev->Vid.EncRes.Detached, detBefore + 2);

  VidRigDown(&R);
  KmdCaseEnd();
}

static VOID TestVideoJobNodeMapping(VOID)
{
  KmdCaseBegin("video node table: multi-node mapping and out-of-range refusal");
  VID_RIG R;
  VidRigUp(&R, &g_VidDrv);
  PGPU_DEVICE Dev = R.Dev;
  const RKG_VID_NODE_TABLE *Tab;
  ULONG nodes;
  uint32_t bad = 0u;

  for (ULONG u = 0; u < (ULONG)RKG_VID_UNIT_COUNT; u++) {
    Dev->Vid.Unit[u].Enable = 1u;
    Dev->Vid.Unit[u].State = RKG_VID_ST_OK;
  }
  Dev->Vid.JpegeEnable = 1u;
  Dev->Vid.JpegeCores = 0xFu;
  Dev->Vid.RgaEnable = 1u;
  Dev->Vid.RgaCores = 0x3u;
  RkgLockAcquire(&Dev->CtlLock);
  RkgVidNodesSet(Dev);
  RkgLockRelease(&Dev->CtlLock);
  Tab = RkgVidNodeTableGet(Dev);
  nodes = RkgVidNodes(Dev);
  KCHECK(Tab != NULL && nodes == RKG_VID_NODE_COUNT_MAX,
    "all video units enabled: table %p, nodes %lu (want %u)", (PVOID)Tab, nodes, (UINT)RKG_VID_NODE_COUNT_MAX);

  if (Tab != NULL) {
    for (ULONG n = 1u; n < nodes; n++) {
      uint32_t e = RkgVidJobEngineOfNode(Tab, (uint32_t)n);
      uint32_t back = RkgVidJobNodeOfEngine(Tab, e);
      if (e >= RKG_VID_ENGINE_COUNT || back != (uint32_t)n) bad++;
    }
    KCHECK(bad == 0u &&
      RkgVidJobEngineOfNode(Tab, RKG_VID_NODE_DECODE) == RKG_VID_ENGINE_VDEC0 &&
      RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_VDEC0) == RKG_VID_NODE_DECODE &&
      RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_VDEC1) == RKG_VID_NODE_DECODE &&
      RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_AV1) == 2u &&
      RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_VENC0) == 3u &&
      RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_VENC1) == 3u &&
      RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_RGA3_0) == 10u &&
      RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_RGA3_1) == 10u &&
      RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_IEP2) == 11u,
      "video node mapping bad=%u, vdec0/1=%u/%u, av1=%u, venc0/1=%u/%u, rga3_0/1=%u/%u, iep2=%u",
      bad, RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_VDEC0), RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_VDEC1),
      RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_AV1), RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_VENC0),
      RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_VENC1), RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_RGA3_0),
      RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_RGA3_1), RkgVidJobNodeOfEngine(Tab, RKG_VID_ENGINE_IEP2));
    uint32_t set1 = RkgVidNodeEngines(Tab, RKG_VID_NODE_DECODE);
    uint32_t set3 = RkgVidNodeEngines(Tab, 3u);
    uint32_t set10 = RkgVidNodeEngines(Tab, 10u);
    KCHECK((set1 & ((1u << RKG_VID_ENGINE_VDEC0) | (1u << RKG_VID_ENGINE_VDEC1))) ==
      ((1u << RKG_VID_ENGINE_VDEC0) | (1u << RKG_VID_ENGINE_VDEC1)) &&
      (set3 & ((1u << RKG_VID_ENGINE_VENC0) | (1u << RKG_VID_ENGINE_VENC1))) ==
      ((1u << RKG_VID_ENGINE_VENC0) | (1u << RKG_VID_ENGINE_VENC1)) &&
      (set10 & ((1u << RKG_VID_ENGINE_RGA3_0) | (1u << RKG_VID_ENGINE_RGA3_1))) ==
      ((1u << RKG_VID_ENGINE_RGA3_0) | (1u << RKG_VID_ENGINE_RGA3_1)),
      "node engine sets: node1=0x%x, node3=0x%x, node10=0x%x", set1, set3, set10);
    KCHECK(RkgVidJobEngineOfNode(Tab, (uint32_t)(RKG_VID_NODE_MAX + 1u)) == RKG_VID_ENGINE_COUNT &&
      RkgVidJobNodeOfEngine(Tab, (uint32_t)(RKG_VID_ENGINE_COUNT + 3u)) == RKG_VID_NODE_3D &&
      RkgVidJobNodeOfEngine(NULL, RKG_VID_ENGINE_VDEC0) == RKG_VID_NODE_3D,
      "out-of-range node/engine safe: engine %u (want %u), node %u (want %u), null table node %u (want %u)",
      RkgVidJobEngineOfNode(Tab, (uint32_t)(RKG_VID_NODE_MAX + 1u)), (UINT)RKG_VID_ENGINE_COUNT,
      RkgVidJobNodeOfEngine(Tab, (uint32_t)(RKG_VID_ENGINE_COUNT + 3u)), (UINT)RKG_VID_NODE_3D,
      RkgVidJobNodeOfEngine(NULL, RKG_VID_ENGINE_VDEC0), (UINT)RKG_VID_NODE_3D);

    NTSTATUS stBad = RkgVidPreempt(Dev, (UINT)nodes, 0x5555u, 0u);
    KCHECK(stBad == STATUS_INVALID_PARAMETER,
      "preempt on out-of-range node %lu returns 0x%08lx (want STATUS_INVALID_PARAMETER)", nodes, stBad);

    // Preempt answer on node 2 (AV1, single engine, no job) exercises vidJobNodeOf to report node 2.
    ULONG n0 = KmdNotifyCount();
    LONG doneBefore = Dev->Vid.Eng[RKG_VID_ENGINE_AV1].VidPreemptDone;
    NTSTATUS stOk = RkgVidPreempt(Dev, 2u, 0x6789u, 0u);
    const DXGKARGCB_NOTIFY_INTERRUPT_DATA *d = KmdNotifyAt(n0);
    KCHECK(NT_SUCCESS(stOk) && Dev->Vid.Eng[RKG_VID_ENGINE_AV1].VidPreemptDone == doneBefore + 1 &&
      KmdNotifyCount() == n0 + 1u && d != NULL && d->InterruptType == DXGK_INTERRUPT_DMA_PREEMPTED &&
      d->DmaPreempted.NodeOrdinal == 2u && d->DmaPreempted.PreemptionFenceId == 0x6789u,
      "preempt via node 2 mapping: status 0x%08lx, done %ld (want %ld), notify count delta %lu, node %u, fence 0x%x",
      stOk, Dev->Vid.Eng[RKG_VID_ENGINE_AV1].VidPreemptDone, doneBefore + 1, KmdNotifyCount() - n0,
      (d != NULL) ? d->DmaPreempted.NodeOrdinal : 0xFFFFFFFFu,
      (d != NULL) ? d->DmaPreempted.PreemptionFenceId : 0u);
  }
  VidRigDown(&R);
  KmdCaseEnd();
}

static VOID TestReportPreemptedDirect(VOID)
{
  VID_RIG R;
  PGPU_DEVICE Dev;
  UINT last = 0u;
  BOOLEAN ok;
  ULONG n0;

  KmdCaseBegin("ddi RkgReportPreempted: callback payload node/fence/last completed");
  VidRigUp(&R, &g_VidDrv);
  Dev = R.Dev;
  Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].VidLastFence = 44;
  n0 = KmdNotifyCount();
  ok = RkgReportPreempted(Dev, RKG_VID_NODE_DECODE, 0x1234u, &last);
  const DXGKARGCB_NOTIFY_INTERRUPT_DATA *d0 = KmdNotifyAt(n0);
  KCHECK(ok != FALSE && last == 44u && KmdNotifyCount() == n0 + 1u && d0 != NULL &&
    d0->InterruptType == DXGK_INTERRUPT_DMA_PREEMPTED && d0->DmaPreempted.NodeOrdinal == RKG_VID_NODE_DECODE &&
    d0->DmaPreempted.PreemptionFenceId == 0x1234u && d0->DmaPreempted.LastCompletedFenceId == 44u &&
    d0->DmaPreempted.EngineOrdinal == 0,
    "node 1 preempt report: ok %u, last %u (want 44), count %lu (want %lu), type %d, node %u (want 1), fence 0x%x "
    "(want 0x1234), lastCompleted %u (want 44)", (UINT)ok, last, KmdNotifyCount(), n0 + 1u,
    d0 ? (int)d0->InterruptType : -1, d0 ? d0->DmaPreempted.NodeOrdinal : 9u,
    d0 ? d0->DmaPreempted.PreemptionFenceId : 0u, d0 ? d0->DmaPreempted.LastCompletedFenceId : 0u);

  Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].VidLastFence = 50;
  last = 0u;
  ok = RkgReportPreempted(Dev, RKG_VID_NODE_DECODE, 0x1235u, &last);
  const DXGKARGCB_NOTIFY_INTERRUPT_DATA *d1 = KmdNotifyAt(n0 + 1u);
  KCHECK(ok != FALSE && last == 50u && KmdNotifyCount() == n0 + 2u && d1 != NULL &&
    d1->InterruptType == DXGK_INTERRUPT_DMA_PREEMPTED && d1->DmaPreempted.NodeOrdinal == RKG_VID_NODE_DECODE &&
    d1->DmaPreempted.PreemptionFenceId == 0x1235u && d1->DmaPreempted.LastCompletedFenceId == 50u,
    "second node 1 preempt report: ok %u, last %u (want 50), count %lu, fence 0x%x (want 0x1235), lastCompleted %u",
    (UINT)ok, last, KmdNotifyCount(), d1 ? d1->DmaPreempted.PreemptionFenceId : 0u,
    d1 ? d1->DmaPreempted.LastCompletedFenceId : 0u);

  Dev->LastCompletedFenceId = 900;
  last = 0u;
  ok = RkgReportPreempted(Dev, 0u, 0x2222u, &last);
  const DXGKARGCB_NOTIFY_INTERRUPT_DATA *d2 = KmdNotifyAt(n0 + 2u);
  KCHECK(ok != FALSE && last == 900u && KmdNotifyCount() == n0 + 3u && d2 != NULL &&
    d2->InterruptType == DXGK_INTERRUPT_DMA_PREEMPTED && d2->DmaPreempted.NodeOrdinal == 0u &&
    d2->DmaPreempted.PreemptionFenceId == 0x2222u && d2->DmaPreempted.LastCompletedFenceId == 900u,
    "node 0 preempt report: ok %u, last %u (want 900), count %lu, node %u, fence 0x%x, lastCompleted %u",
    (UINT)ok, last, KmdNotifyCount(), d2 ? d2->DmaPreempted.NodeOrdinal : 9u,
    d2 ? d2->DmaPreempted.PreemptionFenceId : 0u, d2 ? d2->DmaPreempted.LastCompletedFenceId : 0u);

  last = 123u;
  ok = RkgReportPreempted(Dev, RKG_REPORT_NODES, 0x3333u, &last);
  KCHECK(ok == FALSE && last == 0u && KmdNotifyCount() == n0 + 3u,
    "out-of-range node preempt report: ok %u, last %u (want 0), count %lu (want %lu)", (UINT)ok, last,
    KmdNotifyCount(), n0 + 3u);
  VidRigDown(&R);
  KmdCaseEnd();
}

static VOID TestHwqRejectGatePaths(VOID)
{
  VID_RIG R;
  PGPU_DEVICE Dev;
  NTSTATUS stCtx, stQ, stSub, stLost, stLost2, stSub2;
  LONG ctxDdi0, qDdi0, subDdi0;
  DXGKARG_CREATECONTEXT cc;
  DXGKARG_CREATEHWQUEUE cq;
  DXGKARG_SUBMITCOMMANDTOHWQUEUE sub;
  DXGKARG_CREATEHWCONTEXT hc;
  HANDLE hSys = NULL;
  HANDLE hQueue = NULL;
  RKG_HWQ *W;
  static RKG_HWQ bogus;
  ULONG mark;
  LONG refused0;

  KmdCaseBegin("hwq reject gate: accept path and reject paths change status and counters");
  VidRigUp(&R, &g_VidDrv);
  Dev = R.Dev;
  Dev->Eng->HwSch = RKG_HWSCH_ON;
  Dev->Eng->HwSchActive = 1u;
  Dev->Eng->State = RKGPU_ENGINE_READY;

  // Accept: system context with HwQueueSupported and a system hw queue.
  ctxDdi0 = Dev->Diag.HwDdi[RKG_HWDDI_CREATEHWCONTEXT];
  qDdi0 = Dev->Diag.HwDdi[RKG_HWDDI_CREATEHWQUEUE];
  RtlZeroMemory(&cc, sizeof cc);
  cc.NodeOrdinal = 0u;
  cc.Flags.SystemContext = 1;
  cc.Flags.HwQueueSupported = 1;
  stCtx = RkgDxgkCreateContext(R.hDevice, &cc);
  hSys = cc.hContext;
  RtlZeroMemory(&cq, sizeof cq);
  cq.hHwQueue = (HANDLE)(ULONG_PTR)0x9001u;
  stQ = (hSys != NULL) ? RkgDxgkCreateHwQueue(hSys, &cq) : STATUS_UNSUCCESSFUL;
  hQueue = cq.hHwQueue;
  KCHECK(NT_SUCCESS(stCtx) && hSys != NULL && NT_SUCCESS(stQ) && hQueue != NULL &&
    Dev->Diag.HwDdi[RKG_HWDDI_CREATEHWQUEUE] == qDdi0 + 1,
    "normal hwq accept: ctx status 0x%08lx handle %p, queue status 0x%08lx handle %p (HwDdi CreateHwQueue %ld->%ld)",
    stCtx, hSys, stQ, hQueue, qDdi0, Dev->Diag.HwDdi[RKG_HWDDI_CREATEHWQUEUE]);

  // Reject with valid queue handle but invalid fence address: returns INVALID_PARAMETER, W->RefusedCount increments.
  if (hQueue != NULL) {
    W = (RKG_HWQ *)hQueue;
    refused0 = W->RefusedCount;
    subDdi0 = Dev->Diag.HwDdi[RKG_HWDDI_SUBMITCOMMANDTOHWQUEUE];
    RtlZeroMemory(&sub, sizeof sub);
    RtlZeroMemory(&bogus, sizeof bogus);
    sub.hHwQueue = (HANDLE)&bogus;
    mark = KmdLogMark();
    stSub = RkgDxgkSubmitCommandToHwQueue(Dev, &sub);
    KCHECK(stSub == STATUS_INVALID_PARAMETER && W->RefusedCount == refused0 &&
      Dev->Diag.HwDdi[RKG_HWDDI_SUBMITCOMMANDTOHWQUEUE] == subDdi0 + 1 &&
      KmdLogFind(mark, "is not a live hardware queue") != NULL,
      "bad hw queue handle: status 0x%08lx (want INVALID_PARAMETER), RefusedCount %ld (want unchanged %ld), sub ddi %ld->%ld, "
      "log line present", stSub, W->RefusedCount, refused0, subDdi0,
      Dev->Diag.HwDdi[RKG_HWDDI_SUBMITCOMMANDTOHWQUEUE]);
    refused0 = W->RefusedCount;
    sub.hHwQueue = hQueue;
    sub.HwQueueProgressFenceId = 1u;
    sub.DmaBufferVirtualAddress = 0x1000ull;
    sub.DmaBufferSize = 0u;                          // rejected by submit check (DMA zero)
    sub.HwQueueProgressFenceCpuVa = NULL;            // also invalid fence VA
    mark = KmdLogMark();
    stSub = RkgDxgkSubmitCommandToHwQueue(Dev, &sub);
    KCHECK(stSub == STATUS_INVALID_PARAMETER && W->RefusedCount == refused0 + 1 &&
      KmdLogFind(mark, "the progress fence CPU VA is null or not 8-byte aligned") != NULL,
      "invalid hw queue submit rejected: status 0x%08lx, RefusedCount %ld (want %ld)", stSub, W->RefusedCount,
      refused0 + 1);
    RkgDxgkDestroyHwQueue(hQueue);
  }

  // Device lost: CreateHwContext returns DEVICE_NOT_READY; the first rejection logs the reason and later calls
  // are only counted (the 64th call logs a periodic summary). HwDdi[] increments on every attempt.
  Dev->Eng->State = RKGPU_ENGINE_LOST;
  ctxDdi0 = Dev->Diag.HwDdi[RKG_HWDDI_CREATEHWCONTEXT];
  RtlZeroMemory(&hc, sizeof hc);
  hc.NodeOrdinal = 0u;
  hc.hHwContext = (HANDLE)(ULONG_PTR)0x9100u;
  mark = KmdLogMark();
  stLost = RkgDxgkCreateHwContext(R.hDevice, &hc);
  LONG firstFull = KmdLogCount(mark, "field Eng->State 3 (need READY");
  stLost2 = RkgDxgkCreateHwContext(R.hDevice, &hc);
  KCHECK(stLost == STATUS_NOT_IMPLEMENTED && stLost2 == STATUS_NOT_IMPLEMENTED &&
    Dev->Diag.HwDdi[RKG_HWDDI_CREATEHWCONTEXT] == ctxDdi0 + 2 && firstFull == 1 &&
    KmdLogCount(mark, "field Eng->State 3 (need READY") == 1,
    "lost engine: status 0x%08lx / 0x%08lx (want NOT_IMPLEMENTED), ddi %ld->%ld, full reject lines %ld (want 1 after 2 calls)",
    stLost, stLost2, ctxDdi0, Dev->Diag.HwDdi[RKG_HWDDI_CREATEHWCONTEXT],
    KmdLogCount(mark, "field Eng->State 3 (need READY"));
  for (ULONG i = 0u; i < 62u; i++) (VOID)RkgDxgkCreateHwContext(R.hDevice, &hc);
  KCHECK(Dev->Diag.HwDdi[RKG_HWDDI_CREATEHWCONTEXT] == ctxDdi0 + 64 &&
    KmdLogFind(mark, "same rejection, total 64: create hw context: engine not ready") != NULL,
    "64th same rejection logs periodic summary: ddi count %ld (want %ld), periodic line %s",
    Dev->Diag.HwDdi[RKG_HWDDI_CREATEHWCONTEXT], ctxDdi0 + 64,
    KmdLogFind(mark, "same rejection, total 64: create hw context: engine not ready") ? "present" : "missing");

  // Suspended without runtime power off is also rejected before context allocation.
  Dev->Eng->State = RKGPU_ENGINE_SUSPENDED;
  Dev->Eng->RtpmOff = 0;
  stLost = RkgDxgkCreateHwContext(R.hDevice, &hc);
  KCHECK(stLost == STATUS_NOT_IMPLEMENTED && Dev->Diag.HwDdi[RKG_HWDDI_CREATEHWCONTEXT] == ctxDdi0 + 65,
    "suspended engine without RtpmOff rejected: status 0x%08lx, ddi %ld (want %ld)",
    stLost, Dev->Diag.HwDdi[RKG_HWDDI_CREATEHWCONTEXT], ctxDdi0 + 65);

  // Over-limit private priority on CreateHwQueue (valid owner, bad private fields) is rejected with the gate.
  if (hSys != NULL) {
    RKG_HWQ_PRIV priv;
    RtlZeroMemory(&priv, sizeof priv);
    priv.Magic = RKG_HWQ_PRIV_MAGIC;
    priv.Version = RKG_HWQ_PRIV_VERSION;
    priv.Priority = 16u;                             // valid range 0..15
    priv.RingSize = 4096u;
    RtlZeroMemory(&cq, sizeof cq);
    cq.pPrivateDriverData = &priv;
    cq.PrivateDriverDataSize = sizeof priv;
    qDdi0 = Dev->Diag.HwDdi[RKG_HWDDI_CREATEHWQUEUE];
    mark = KmdLogMark();
    stQ = RkgDxgkCreateHwQueue(hSys, &cq);
    KCHECK(stQ == STATUS_NOT_IMPLEMENTED && cq.hHwQueue == NULL &&
      Dev->Diag.HwDdi[RKG_HWDDI_CREATEHWQUEUE] == qDdi0 + 1 &&
      KmdLogFind(mark, "private priority 16 (valid 0..15)") != NULL,
      "over-limit priority 16: status 0x%08lx, handle %p (want NULL), ddi %ld->%ld, full reject line %s",
      stQ, cq.hHwQueue, qDdi0, Dev->Diag.HwDdi[RKG_HWDDI_CREATEHWQUEUE],
      KmdLogFind(mark, "private priority 16 (valid 0..15)") ? "present" : "missing");
    stQ = RkgDxgkCreateHwQueue(hSys, &cq);
    KCHECK(stQ == STATUS_NOT_IMPLEMENTED && KmdLogCount(mark, "private priority 16 (valid 0..15)") == 1,
      "second priority-16 rejection: status 0x%08lx, full line count %ld (want 1)", stQ,
      KmdLogCount(mark, "private priority 16 (valid 0..15)"));
  }

  // Null adapter submit rejection: gate logs once; return code is INVALID_PARAMETER.
  mark = KmdLogMark();
  stSub = RkgDxgkSubmitCommandToHwQueue(NULL, NULL);
  stSub2 = RkgDxgkSubmitCommandToHwQueue(NULL, NULL);
  KCHECK(stSub == STATUS_INVALID_PARAMETER && stSub2 == STATUS_INVALID_PARAMETER &&
    KmdLogCount(mark, "hAdapter is NULL") == 1,
    "null adapter submit: status 0x%08lx / 0x%08lx, full line count %ld (want 1)", stSub, stSub2,
    KmdLogCount(mark, "hAdapter is NULL"));

  if (hSys != NULL) {
    NTSTATUS stD = RkgDxgkDestroyContext(hSys);
    KCHECK(NT_SUCCESS(stD), "system context destroyed: 0x%08lx", stD);
  }
  VidRigDown(&R);
  KmdCaseEnd();
}

static VOID TestEscNeedsEngine(VOID)
{
  static const ULONG needCodes[] = {
    RKGPU_ESC_PANTHOR_DEV_QUERY, RKGPU_ESC_GROUP_GET_STATE, RKGPU_ESC_PANTHOR_TILER_HEAP_CREATE,
    RKGPU_ESC_PANTHOR_TILER_HEAP_DESTROY, RKGPU_ESC_DEVICE_INFO
  };
  static const ULONG needIn[] = { 16u, 16u, 40u, 8u, 176u };
  static UCHAR Buf[4096];
  VID_RIG R;
  PGPU_DEVICE Dev;
  PRKG_ENGINE savedEng;
  NTSTATUS st;
  struct rkgpu_version ver;
  rkgpu_diag_counters diag;
  rkgpu_disp_state ds;
  uint32_t badNeed = 0u;
  uint32_t badNoNeed = 0u;

  KmdCaseBegin("escape RkgEscNeedsEngine: engine-required codes vs version/diag queries");
  VidRigUp(&R, &g_VidDrv);
  Dev = R.Dev;
  savedEng = Dev->Eng;
  Dev->Eng = NULL;
  for (ULONG i = 0u; i < 5u; i++) {
    rkgpu_esc_hdr *Hdr = (rkgpu_esc_hdr *)Buf;
    DXGKARG_ESCAPE esc;
    RtlZeroMemory(Buf, sizeof Buf);
    Hdr->magic = RKGPU_ESC_MAGIC;
    Hdr->abi = RKGPU_WDDM_ABI_VERSION;
    Hdr->total_size = RKGPU_ESC_ARGS_OFFSET + needIn[i];
    Hdr->code = needCodes[i];
    Hdr->args_size = needIn[i];
    RtlZeroMemory(&esc, sizeof esc);
    esc.hDevice = R.hDevice;
    esc.pPrivateDriverData = Buf;
    esc.PrivateDriverDataSize = Hdr->total_size;
    st = RkgDxgkEscape(Dev, &esc);
    if (!(NT_SUCCESS(st) && Hdr->status == (int32_t)STATUS_INVALID_DEVICE_STATE)) badNeed++;
  }
  KCHECK(badNeed == 0u,
    "engine-required escape codes (0xC00,0xC0A,0xC0B,0xC0C,0xC80) with Dev->Eng=NULL all report "
    "STATUS_INVALID_DEVICE_STATE: bad %u", badNeed);

  // Codes that do not need an engine still work with Dev->Eng == NULL.
  {
    rkgpu_esc_hdr *Hdr = (rkgpu_esc_hdr *)Buf;
    DXGKARG_ESCAPE esc;
    RtlZeroMemory(Buf, sizeof Buf);
    Hdr->magic = RKGPU_ESC_MAGIC;
    Hdr->abi = RKGPU_WDDM_ABI_VERSION;
    Hdr->total_size = RKGPU_ESC_ARGS_OFFSET + (ULONG)sizeof(struct rkgpu_version);
    Hdr->code = RKGPU_ESC_VERSION;
    Hdr->args_size = (ULONG)sizeof(struct rkgpu_version);
    RtlZeroMemory(&esc, sizeof esc);
    esc.hDevice = R.hDevice;
    esc.pPrivateDriverData = Buf;
    esc.PrivateDriverDataSize = Hdr->total_size;
    st = RkgDxgkEscape(Dev, &esc);
    RtlZeroMemory(&ver, sizeof ver);
    if (NT_SUCCESS(st) && Hdr->status == 0) RtlCopyMemory(&ver, Buf + RKGPU_ESC_ARGS_OFFSET, sizeof ver);
    if (!(NT_SUCCESS(st) && Hdr->status == 0 && (uint32_t)ver.version_major != 0u && (uint32_t)ver.version_minor != 0u)) badNoNeed++;
    KCHECK(NT_SUCCESS(st) && Hdr->status == 0 && (uint32_t)ver.version_major == (uint32_t)RKGPU_PANTHOR_MAJOR &&
      (uint32_t)ver.version_minor == (uint32_t)RKGPU_PANTHOR_MINOR && ver.uapi_abi == RKGPU_UAPI_ABI_VERSION,
      "version escape 0xC40 with Dev->Eng=NULL: status 0x%08lx hdr %d, major %u minor %u abi %u", st, Hdr->status,
      ver.version_major, ver.version_minor, ver.uapi_abi);
  }
  {
    rkgpu_esc_hdr *Hdr = (rkgpu_esc_hdr *)Buf;
    DXGKARG_ESCAPE esc;
    ULONG size = RKGPU_ESC_ARGS_OFFSET + (ULONG)sizeof(rkgpu_diag_counters);
    RtlZeroMemory(Buf, sizeof Buf);
    Hdr->magic = RKGPU_ESC_MAGIC;
    Hdr->abi = RKGPU_WDDM_ABI_VERSION;
    Hdr->total_size = size;
    Hdr->code = RKGPU_ESC_DIAG_COUNTERS;
    Hdr->args_size = 0u;
    RtlZeroMemory(&esc, sizeof esc);
    esc.hDevice = R.hDevice;
    esc.pPrivateDriverData = Buf;
    esc.PrivateDriverDataSize = size;
    st = RkgDxgkEscape(Dev, &esc);
    RtlZeroMemory(&diag, sizeof diag);
    if (NT_SUCCESS(st) && Hdr->status == 0) RtlCopyMemory(&diag, Buf + RKGPU_ESC_ARGS_OFFSET, sizeof diag);
    if (!(NT_SUCCESS(st) && Hdr->status == 0 && diag.magic == RKGPU_DIAG_MAGIC)) badNoNeed++;
    KCHECK(NT_SUCCESS(st) && Hdr->status == 0 && diag.magic == RKGPU_DIAG_MAGIC &&
      diag.ddi_count == (uint32_t)RKG_DDI_COUNT,
      "diag counters escape 0xE01 with Dev->Eng=NULL: status 0x%08lx hdr %d, magic 0x%x (want 0x%x), ddi_count %u "
      "(want %u)", st, Hdr->status, diag.magic, RKGPU_DIAG_MAGIC, diag.ddi_count, (UINT)RKG_DDI_COUNT);
  }
  {
    rkgpu_esc_hdr *Hdr = (rkgpu_esc_hdr *)Buf;
    DXGKARG_ESCAPE esc;
    ULONG size = RKGPU_ESC_ARGS_OFFSET + (ULONG)sizeof(rkgpu_disp_state);
    RtlZeroMemory(Buf, sizeof Buf);
    Hdr->magic = RKGPU_ESC_MAGIC;
    Hdr->abi = RKGPU_WDDM_ABI_VERSION;
    Hdr->total_size = size;
    Hdr->code = RKGPU_ESC_DISP_STATE;
    Hdr->args_size = 0u;
    RtlZeroMemory(&esc, sizeof esc);
    esc.pPrivateDriverData = Buf;
    esc.PrivateDriverDataSize = size;
    st = RkgDxgkEscape(Dev, &esc);
    RtlZeroMemory(&ds, sizeof ds);
    if (NT_SUCCESS(st) && Hdr->status == 0) RtlCopyMemory(&ds, Buf + RKGPU_ESC_ARGS_OFFSET, sizeof ds);
    if (!(NT_SUCCESS(st) && Hdr->status == 0 && ds.Size == sizeof ds)) badNoNeed++;
    KCHECK(NT_SUCCESS(st) && Hdr->status == 0 && ds.Size == (uint32_t)sizeof(ds) &&
      ds.Version == RKGPU_DISP_STATE_VERSION,
      "disp state escape 0xE03 with Dev->Eng=NULL: status 0x%08lx hdr %d, size %u version %u", st, Hdr->status,
      ds.Size, ds.Version);
  }
  Dev->Eng = savedEng;
  KCHECK(badNoNeed == 0u, "no-engine escape codes (version, diag counters, disp state): bad %u", badNoNeed);
  VidRigDown(&R);
  KmdCaseEnd();
}

// =====================================================================================================================
// Result assertions for escape.c (refusal registry, segment buckets, diag paging/alloc snapshot,
// VOP2 readable gate and second-engine escape segment) and vdec.c helpers.
// =====================================================================================================================
static NTSTATUS VidT8Esc(PGPU_DEVICE Dev, HANDLE hDevice, UCHAR *Buf, ULONG Size, ULONG Code, ULONG ArgsSize,
                         ULONG FlagsValue, rkgpu_esc_hdr **HdrOut)
{
  rkgpu_esc_hdr *Hdr = (rkgpu_esc_hdr *)Buf;
  DXGKARG_ESCAPE Esc;

  RtlZeroMemory(Buf, Size);
  Hdr->magic = RKGPU_ESC_MAGIC;
  Hdr->abi = RKGPU_WDDM_ABI_VERSION;
  Hdr->total_size = Size;
  Hdr->code = Code;
  Hdr->args_size = ArgsSize;
  RtlZeroMemory(&Esc, sizeof Esc);
  Esc.hDevice = hDevice;
  Esc.pPrivateDriverData = Buf;
  Esc.PrivateDriverDataSize = Size;
  Esc.Flags.Value = FlagsValue;
  if (HdrOut != NULL) *HdrOut = Hdr;
  return RkgDxgkEscape(Dev, &Esc);
}

static VOID TestEscRefusalSlotsAndNames(VOID)
{
  static UCHAR Buf[512];
  static UCHAR Buf2[64];
  VID_RIG R;
  PGPU_DEVICE Dev;
  rkgpu_esc_hdr *Hdr = NULL;
  rkgpu_esc_hdr *Hdr2 = NULL;
  NTSTATUS st, st2, st3;
  ULONG mark;
  const char *line1, *line2;
  const char *names[6] = { "OFF", "ON", "FW_LOADED", "FW_RUNNING", "BROKEN", "OFF_KEPT" };
  ULONG badState = 0;

  KmdCaseBegin("escape refusal slots, VM caller detection and step/state names");
  VidRigUp(&R, &g_VidDrv);
  Dev = R.Dev;
  mark = KmdLogMark();
  st = VidT8Esc(Dev, R.hDevice, Buf, sizeof Buf, RKGPU_ESC_VERSION, (ULONG)sizeof(struct rkgpu_version),
                0x00000020u /*Flags.VirtualMachineData*/, &Hdr);
  st2 = VidT8Esc(Dev, R.hDevice, Buf2, sizeof Buf2, RKGPU_ESC_LOOPBACK, 4u, 0x00000020u, &Hdr2);
  st3 = VidT8Esc(Dev, R.hDevice, Buf, sizeof Buf, RKGPU_ESC_VERSION, (ULONG)sizeof(struct rkgpu_version),
                 0x00000020u, &Hdr);
  line1 = KmdLogFind(mark, "(0xc40) refused at VM guest:");
  line2 = KmdLogFind(mark, "(0xe00) refused at VM guest:");
  KCHECK(NT_SUCCESS(st) && Hdr != NULL && Hdr->status == (int32_t)STATUS_ACCESS_DENIED &&
    NT_SUCCESS(st2) && Hdr2 != NULL && Hdr2->status == (int32_t)STATUS_ACCESS_DENIED &&
    NT_SUCCESS(st3) && Hdr != NULL && Hdr->status == (int32_t)STATUS_ACCESS_DENIED &&
    line1 != NULL && line2 != NULL && KmdLogCount(mark, "refused at VM guest:") == 2 &&
    KmdLogFind(mark, "VM process may only send codes marked for guests") != NULL,
    "VM caller refusal: status 0x%08lx/0x%08lx hdr %d/%d, lines for 0xc40 %s and 0xe00 %s, total VM guest lines %ld "
    "(want 2: distinct slots, duplicates only counted)", st, st2, Hdr ? Hdr->status : -1, Hdr2 ? Hdr2->status : -1,
    line1 ? "present" : "missing", line2 ? "present" : "missing", KmdLogCount(mark, "refused at VM guest:"));
  for (ULONG i = 0; i < 6u; i++) {
    const char *n = GpuStateName(i);
    if (n == NULL || strcmp(n, names[i]) != 0) badState++;
  }
  if (strcmp(GpuStateName(99u), "?") != 0) badState++;
  KCHECK(badState == 0u, "GpuStateName maps 0..5 and out-of-range: %lu mismatches (state 1=%s, 99=%s)", badState,
    GpuStateName(1u), GpuStateName(99u));
  VidRigDown(&R);
  KmdCaseEnd();
}

static VOID TestEscDiagSegmentsAndFill(VOID)
{
  static UCHAR Buf[2048];
  static UCHAR Small[256];
  VID_RIG R;
  PGPU_DEVICE Dev;
  rkgpu_esc_hdr *Hdr = NULL;
  rkgpu_diag_counters *D;
  NTSTATUS st;
  ULONG bad = 0u;
  const uint32_t pgOps[4] = { 0x111u, 0x222u, 0x333u, 0x444u };
  const uint32_t pgScalars[14] = { 0x10u, 0x11u, 0x12u, 0x13u, 0x14u, 0x15u, 0x16u,
                                   0x17u, 0x18u, 0x19u, 0x1Au, 0x1Bu, 0x1Cu, 0x1Du };
  const uint32_t allocVals[11] = { 0x20u, 0x21u, 0x22u, 0x23u, 0x24u, 0x25u, 0x26u,
                                   0x27u, 0x28u, 0x29u, 0x2Au };
  const ULONG allocOff[11] = {
    (ULONG)FIELD_OFFSET(RKG_DIAG, AllocCreated), (ULONG)FIELD_OFFSET(RKG_DIAG, AllocDestroyed),
    (ULONG)FIELD_OFFSET(RKG_DIAG, AllocFreed), (ULONG)FIELD_OFFSET(RKG_DIAG, AllocOpened),
    (ULONG)FIELD_OFFSET(RKG_DIAG, AllocClosed), (ULONG)FIELD_OFFSET(RKG_DIAG, AllocRejected),
    (ULONG)FIELD_OFFSET(RKG_DIAG, AllocBadHandle), (ULONG)FIELD_OFFSET(RKG_DIAG, AllocResidentOn),
    (ULONG)FIELD_OFFSET(RKG_DIAG, AllocResidentOff), (ULONG)FIELD_OFFSET(RKG_DIAG, AllocResidencyForeign),
    (ULONG)FIELD_OFFSET(RKG_DIAG, NullSubmits)
  };
  const uint32_t pgIdx[14] = {
    RKG_PGC_IMMEDIATE, RKG_PGC_RECORDS, RKG_PGC_EXECUTED, RKG_PGC_INSUFFICIENT, RKG_PGC_PTE_WRITTEN,
    RKG_PGC_BAD, RKG_PGC_RESERVED_HITS, RKG_PGC_EVICT_NOTIFY, RKG_PGC_PROCESS_CREATED, RKG_PGC_PROCESS_DESTROYED,
    RKG_PGC_RESV_OK, RKG_PGC_RESV_FAIL, RKG_PGC_SET_ROOT, RKG_PGC_DC_CLEAN
  };

  KmdCaseBegin("escape diag snapshot fills paging/alloc and segment buckets");
  VidRigUp(&R, &g_VidDrv);
  Dev = R.Dev;
  for (ULONG i = 0; i < 4u; i++) Dev->Diag.PgOp[i + 2u] = (LONG)pgOps[i];
  for (ULONG i = 0; i < 14u; i++) Dev->Diag.Pg[pgIdx[i]] = (LONG)pgScalars[i];
  for (ULONG i = 0; i < 11u; i++) {
    *(volatile LONG *)((PUCHAR)&Dev->Diag + allocOff[i]) = (LONG)allocVals[i];
  }
  Dev->Diag.EscapeBySeg[0] = 0;
  Dev->Diag.EscapeBySeg[1] = 0;
  Dev->Diag.EscapeBySeg[2] = 0;
  st = VidT8Esc(Dev, R.hDevice, Buf, RKGPU_ESC_ARGS_OFFSET + (ULONG)sizeof(rkgpu_diag_counters),
                RKGPU_ESC_DIAG_COUNTERS, 0u, 0u, &Hdr);
  D = (rkgpu_diag_counters *)(Buf + RKGPU_ESC_ARGS_OFFSET);
  if (!(NT_SUCCESS(st) && Hdr->status == 0 && D->magic == RKGPU_DIAG_MAGIC && D->size == sizeof(*D))) bad++;
  for (ULONG i = 0; i < 4u; i++) if (D->paging.op[i + 2u] != pgOps[i]) bad++;
  if (D->paging.immediate != pgScalars[0] || D->paging.records != pgScalars[1] ||
      D->paging.executed != pgScalars[2] || D->paging.insufficient != pgScalars[3] ||
      D->paging.pte_written != pgScalars[4] || D->paging.bad != pgScalars[5] ||
      D->paging.reserved_hits != pgScalars[6] || D->paging.evict_notify != pgScalars[7] ||
      D->paging.process_created != pgScalars[8] || D->paging.process_destroyed != pgScalars[9] ||
      D->paging.resv_ok != pgScalars[10] || D->paging.resv_fail != pgScalars[11] ||
      D->paging.set_root != pgScalars[12] || D->paging.dc_clean != pgScalars[13]) bad++;
  if (D->alloc.created != allocVals[0] || D->alloc.destroyed != allocVals[1] || D->alloc.freed != allocVals[2] ||
      D->alloc.opened != allocVals[3] || D->alloc.closed != allocVals[4] || D->alloc.rejected != allocVals[5] ||
      D->alloc.bad_handle != allocVals[6] || D->alloc.resident_on != allocVals[7] ||
      D->alloc.resident_off != allocVals[8] || D->alloc.residency_foreign != allocVals[9] ||
      D->alloc.null_submits != allocVals[10]) bad++;
  if (D->escape_by_seg[0] != 0u || D->escape_by_seg[1] != 0u || D->escape_by_seg[2] != 1u) bad++;
  KCHECK(bad == 0u,
    "diag counters 0xE01 snapshot: bad=%u, status 0x%08lx hdr %d, paging op2 0x%x immediate 0x%x dc_clean 0x%x, "
    "alloc created 0x%x null_submits 0x%x, seg %u/%u/%u (want 0/0/1)", bad, st, Hdr ? Hdr->status : -1,
    D->paging.op[2], D->paging.immediate, D->paging.dc_clean, D->alloc.created, D->alloc.null_submits,
    D->escape_by_seg[0], D->escape_by_seg[1], D->escape_by_seg[2]);

  // Segment buckets: 0x800 -> [0], 0xC40 -> [1], 0xE01 -> [2]; deleting RkgEscSegIndex puts all in [0].
  Dev->Diag.EscapeBySeg[0] = 0;
  Dev->Diag.EscapeBySeg[1] = 0;
  Dev->Diag.EscapeBySeg[2] = 0;
  (VOID)VidT8Esc(Dev, NULL, Small, sizeof Small, RKGPU_ESC_GET_STATE, 0u, 0u, NULL);
  (VOID)VidT8Esc(Dev, R.hDevice, Buf, sizeof Buf, RKGPU_ESC_VERSION, (ULONG)sizeof(struct rkgpu_version), 0u, NULL);
  (VOID)VidT8Esc(Dev, R.hDevice, Buf, RKGPU_ESC_ARGS_OFFSET + (ULONG)sizeof(rkgpu_diag_counters),
                 RKGPU_ESC_DIAG_COUNTERS, 0u, 0u, NULL);
  KCHECK(Dev->Diag.EscapeBySeg[0] == 1 && Dev->Diag.EscapeBySeg[1] == 1 && Dev->Diag.EscapeBySeg[2] == 1,
    "escape segment buckets after 0x800/0xC40/0xE01: %ld/%ld/%ld (want 1/1/1)",
    Dev->Diag.EscapeBySeg[0], Dev->Diag.EscapeBySeg[1], Dev->Diag.EscapeBySeg[2]);
  VidRigDown(&R);
  KmdCaseEnd();
}

static VOID TestEscDispReadableAndVideoSecondEngine(VOID)
{
  static UCHAR Buf[8192];
  static RKG_DISP FakeDisp;
  VID_RIG R;
  PGPU_DEVICE Dev;
  rkgpu_esc_hdr *Hdr = NULL;
  NTSTATUS st, stD3;
  ULONG gammaOff;
  RKG_DISP_GAMMA_DIAG *G;
  PRKG_DEVICE DevObj;
  const ULONG64 Pa = 0xFDE00000ull;
  ULONG mark;
  rkgpu_video_state Vs;
  NTSTATUS stV;

  KmdCaseBegin("escape 0xE03 VOP2 readable gate and 0xE08 second engine segment");
  VidRigUp(&R, &g_VidDrv);
  Dev = R.Dev;
  DevObj = (PRKG_DEVICE)R.hDevice;
  if (DevObj != NULL) DevObj->IsAdmin = TRUE;
  RtlZeroMemory(&FakeDisp, sizeof FakeDisp);
  FakeDisp.Vop2 = (volatile ULONG *)kshim_mmio_add("vop2t8", Pa, 0x2000u, NULL, NULL, NULL);
  FakeDisp.Vop2Len = 0x2000u;
  if (FakeDisp.Vop2 != NULL) {
    kshim_mmio_poke32(Pa + RKG_DISP_VOP2_LUT_PORT_SEL, 0x00003000u);
    kshim_mmio_poke32(Pa + RKG_DISP_VOP2_VP_DSP_CTRL(RkgDispPortHw[0].Vp),
                      RKG_DISP_VOP2_VP_DSP_LUT_EN | RKG_DISP_VOP2_VP_DSP_GAMMA_UPDATE);
    kshim_mmio_poke32(Pa + RKG_DISP_VOP2_VP_DSP_CTRL(RkgDispPortHw[1].Vp),
                      RKG_DISP_VOP2_VP_DSP_LUT_EN);
  }
  Dev->Disp = &FakeDisp;
  Dev->PowerState = PowerDeviceD0;
  gammaOff = (ULONG)(sizeof(rkgpu_disp_state) + sizeof(RKG_DISP_MPO_STATE) + sizeof(RKG_DISP_DESK_STATE) +
                     sizeof(RKG_DISP_MPO_DDI_STATE) + sizeof(RKG_DISP_WIRE_STATE) + sizeof(RKG_DISP_PRESENT_STATE) +
                     sizeof(RKG_DISP_MPO_COUNT_STATE));
  st = VidT8Esc(Dev, R.hDevice, Buf, sizeof Buf, RKGPU_ESC_DISP_STATE, 0u, 0u, &Hdr);
  G = (RKG_DISP_GAMMA_DIAG *)(Buf + RKGPU_ESC_ARGS_OFFSET + gammaOff);
  KCHECK(FakeDisp.Vop2 != NULL && NT_SUCCESS(st) && Hdr->status == 0 && G->Valid == 1u && G->RegsValid == 1u &&
    G->LutPortSel == 3u && G->Port[0].LutEn == 1u && G->Port[0].GammaUpdate == 1u &&
    G->Port[1].LutEn == 1u && G->Port[1].GammaUpdate == 0u,
    "0xE03 at D0 with mapped VOP2 reads the gamma block: st 0x%08lx hdr %d valid %u regsValid %u lutPortSel %u "
    "p0 %u/%u p1 %u/%u (want 1/1/3 and 1/1,1/0)", st, Hdr ? Hdr->status : -1, G->Valid, G->RegsValid, G->LutPortSel,
    G->Port[0].LutEn, G->Port[0].GammaUpdate, G->Port[1].LutEn, G->Port[1].GammaUpdate);

  Dev->PowerState = PowerDeviceD3;
  mark = KmdLogMark();
  stD3 = VidT8Esc(Dev, R.hDevice, Buf, sizeof Buf, RKGPU_ESC_DISP_STATE, 0u, 0u, &Hdr);
  G = (RKG_DISP_GAMMA_DIAG *)(Buf + RKGPU_ESC_ARGS_OFFSET + gammaOff);
  KCHECK(NT_SUCCESS(stD3) && Hdr->status == 0 && G->Valid == 1u && G->RegsValid == 0u &&
    G->Port[0].LutEn == 0u && KmdLogFind(mark, "VOP2 registers not read") != NULL,
    "0xE03 at D3 does not read VOP2 registers: st 0x%08lx hdr %d regsValid %u lutEn %u, skip line %s",
    stD3, Hdr ? Hdr->status : -1, G->RegsValid, G->Port[0].LutEn,
    KmdLogFind(mark, "VOP2 registers not read") ? "present" : "missing");
  Dev->Disp = NULL;
  Dev->PowerState = PowerDeviceD0;
  if (DevObj != NULL) DevObj->IsAdmin = FALSE;

  // 0xE08: enable every unit so the encode node has both cores; RkgEscVidSecondEngine must pick VENC1 (4), not VDEC0.
  for (ULONG u = 0; u < (ULONG)RKG_VID_UNIT_COUNT; u++) {
    Dev->Vid.Unit[u].Enable = 1u;
    Dev->Vid.Unit[u].State = RKG_VID_ST_OK;
  }
  RkgLockAcquire(&Dev->CtlLock);
  RkgVidNodesSet(Dev);
  RkgLockRelease(&Dev->CtlLock);
  Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].VidSubmit = 0x11111111;
  Dev->Vid.Eng[RKG_VID_ENGINE_VENC1].VidSubmit = 0x22222222;
  Dev->Vid.Eng[RKG_VID_ENGINE_VENC1].VidJobDone = 0x33;
  RtlZeroMemory(&Vs, sizeof Vs);
  stV = VidCallVideoState(Dev, &Vs);
  KCHECK(NT_SUCCESS(stV) && Vs.EncNode != 0u && Vs.Ve1Node == Vs.EncNode &&
    Vs.Ve1Submit == 0x22222222u && Vs.Ve1Done == 0x33u && Vs.Ve1Submit != 0x11111111u,
    "0xE08 Ve1 segment comes from the second engine of the encode node: st 0x%08lx EncNode %u Ve1Node %u "
    "Ve1Submit 0x%x (want 0x22222222, not vdec0 0x11111111) Ve1Done 0x%x",
    stV, Vs.EncNode, Vs.Ve1Node, Vs.Ve1Submit, Vs.Ve1Done);
  VidRigDown(&R);
  KmdCaseEnd();
}

static VOID TestVdecHelpersAndDpc(VOID)
{
  VID_RIG R;
  PGPU_DEVICE Dev;
  static const char *const kSysKind[RKG_VID_ENGINE_COUNT] = {
    "decode", "decode", "encode", "decode", "encode", "decode", "decode",
    "encode", "encode", "encode", "encode", "process", "process", "process"
  };
  static const uint32_t kSysUnit[RKG_VID_ENGINE_COUNT] = {
    0u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u
  };
  ULONG badSys = 0u;
  LONG baseRej, baseRef;
  ULONG mark, markQ;
  DXGKARG_CREATEPROCESS cp2;
  DXGKARG_CREATEDEVICE cd2;
  DXGKARG_CREATECONTEXT cc2;
  NTSTATUS stp, std2, stc2, st1, st2, stBad1, stBad2;
  HANDLE hCtx2 = NULL;
  RKG_VID_SUB_DEC_PRIV bad;
  DXGKARG_SUBMITCOMMANDVIRTUAL a;
  LONG dpc0;
  ULONG pend;

  KmdCaseBegin("vdec helpers: engine sys, resetting, inflight reset, job claim, queue logs, DPC take");
  VidRigUp(&R, &g_VidDrv);
  Dev = R.Dev;

  for (ULONG e = 0; e < (ULONG)RKG_VID_ENGINE_COUNT; e++) {
    const RKG_VID_ENG_SYS *S = RkgVidEngSys(e);
    if (S == NULL || S->Kind == NULL || strcmp(S->Kind, kSysKind[e]) != 0 || S->StatusUnit != kSysUnit[e]) badSys++;
  }
  if (RkgVidEngSys((ULONG)RKG_VID_ENGINE_COUNT) != NULL ||
      RkgVidEngSys((ULONG)RKG_VID_ENGINE_COUNT + 3u) != NULL) badSys++;
  KCHECK(badSys == 0u, "RkgVidEngSys maps all %u engines and out-of-range NULL: bad %u, e0 %s/%u e2 %s/%u "
    "e11 %s/%u", (UINT)RKG_VID_ENGINE_COUNT, badSys,
    RkgVidEngSys(0u) ? RkgVidEngSys(0u)->Kind : "(null)", RkgVidEngSys(0u) ? RkgVidEngSys(0u)->StatusUnit : 9u,
    RkgVidEngSys(2u) ? RkgVidEngSys(2u)->Kind : "(null)", RkgVidEngSys(2u) ? RkgVidEngSys(2u)->StatusUnit : 9u,
    RkgVidEngSys(11u) ? RkgVidEngSys(11u)->Kind : "(null)",
    RkgVidEngSys(11u) ? RkgVidEngSys(11u)->StatusUnit : 9u);

  Dev->Vid.Eng[0].VidResetAsk = 1;
  Dev->Vid.Eng[1].VidResetAsk = 0;
  BOOLEAN r1 = RkgVidResettingOf(Dev, 0u);
  BOOLEAN r0 = RkgVidResettingOf(Dev, 1u);
  BOOLEAN rx = RkgVidResettingOf(Dev, (ULONG)RKG_VID_ENGINE_COUNT);
  Dev->Vid.Eng[0].VidResetAsk = 0;
  KCHECK(r1 != FALSE && r0 == FALSE && rx == FALSE,
    "RkgVidResettingOf: ask=1 -> %u (want 1), ask=0 -> %u (want 0), out-of-range -> %u (want 0)",
    (UINT)r1, (UINT)r0, (UINT)rx);

  for (ULONG e = 0; e < (ULONG)RKG_VID_ENGINE_COUNT; e++) {
    Dev->Vid.Eng[e].VidInflightMax = (LONG)(e + 5u);
    Dev->Vid.Eng[e].RcbReplaced = (LONG)(e + 7u);
    Dev->Vid.Eng[e].RcbReadback = 1;
  }
  for (ULONG n = 0; n < (ULONG)RKG_VID_NODE_COUNT_MAX; n++) {
    Dev->Vid.McNode[n].Cnt.NodeInflightMax = 5u;
    Dev->Vid.McNode[n].Cnt.PairStart = 6u;
    Dev->Vid.McNode[n].Cnt.OrderHeld = 7u;
    Dev->Vid.McNode[n].Cnt.OrderHeldMax = 8u;
    Dev->Vid.McNode[n].Ask = 1;
    Dev->Vid.McNode[n].AskFence = 9;
    Dev->Vid.McNode[n].DbgShown = 10;
  }
  RkgVidInflightReset(Dev);
  ULONG dirty = 0u;
  for (ULONG e = 0; e < (ULONG)RKG_VID_ENGINE_COUNT; e++) {
    if (Dev->Vid.Eng[e].VidInflightMax != 0 || Dev->Vid.Eng[e].RcbReplaced != 0 ||
        Dev->Vid.Eng[e].RcbReadback != 0) dirty++;
  }
  for (ULONG n = 0; n < (ULONG)RKG_VID_NODE_COUNT_MAX; n++) {
    if (Dev->Vid.McNode[n].Cnt.NodeInflightMax != 0u || Dev->Vid.McNode[n].Cnt.PairStart != 0u ||
        Dev->Vid.McNode[n].Cnt.OrderHeld != 0u || Dev->Vid.McNode[n].Cnt.OrderHeldMax != 0u ||
        Dev->Vid.McNode[n].Ask != 0 || Dev->Vid.McNode[n].AskFence != 0 || Dev->Vid.McNode[n].DbgShown != 0)
      dirty++;
  }
  KCHECK(dirty == 0u, "RkgVidInflightReset clears engine inflight/Rcb and node counters: %lu dirty field group(s)",
    dirty);

  // Fresh process/device/context: each VM Seq gets its own rejection claim slot.
  RtlZeroMemory(&cp2, sizeof cp2);
  cp2.hDxgkProcess = (HANDLE)(ULONG_PTR)0x7100;
  stp = RkgDxgkCreateProcess(Dev, &cp2);
  RtlZeroMemory(&cd2, sizeof cd2);
  cd2.hKmdProcess = cp2.hKmdProcess;
  std2 = NT_SUCCESS(stp) ? RkgDxgkCreateDevice(Dev, &cd2) : stp;
  RKG_VID_CTX_PRIV cpriv;
  RtlZeroMemory(&cpriv, sizeof cpriv);
  cpriv.Magic = RKG_VID_CTX_PRIV_MAGIC;
  cpriv.Version = RKG_VID_CTX_PRIV_VERSION;
  cpriv.Unit = 1u;
  RtlZeroMemory(&cc2, sizeof cc2);
  cc2.NodeOrdinal = RKG_VID_NODE_DECODE;
  cc2.pPrivateDriverData = &cpriv;
  cc2.PrivateDriverDataSize = sizeof cpriv;
  Dev->Vid.Unit[RKG_VID_UNIT_VENC0].Running = TRUE;
  markQ = KmdLogMark();
  stc2 = NT_SUCCESS(std2) ? RkgDxgkCreateContext(cd2.hDevice, &cc2) : std2;
  hCtx2 = cc2.hContext;
  KCHECK(NT_SUCCESS(stp) && NT_SUCCESS(std2) && NT_SUCCESS(stc2) && hCtx2 != NULL,
    "fresh VM process/device/context: 0x%08lx/0x%08lx/0x%08lx, hCtx %p", stp, std2, stc2, hCtx2);
  KCHECK(hCtx2 != NULL && KmdLogFind(markQ, "ready (one job at a time, completions reported on node 1)") != NULL &&
    KmdLogFind(markQ, "ready (engine 2, one job at a time") != NULL &&
    KmdLogFind(markQ, "ready (engine 3, one job at a time") != NULL,
    "queue-ready lines: vdec0 %s, venc engine 2 %s, vdec1 engine 3 %s",
    KmdLogFind(markQ, "ready (one job at a time") ? "present" : "missing",
    KmdLogFind(markQ, "ready (engine 2,") ? "present" : "missing",
    KmdLogFind(markQ, "ready (engine 3,") ? "present" : "missing");

  PRKG_PROCESS P2 = NT_SUCCESS(stp) ? RkgProcessFromHandle(cp2.hKmdProcess) : NULL;
  ULONG64 savedShad = (P2 != NULL) ? P2->VidShadPa : 0ull;
  if (P2 != NULL) P2->VidShadPa = 0ull;
  baseRef = Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].VidRefused[RKG_VID_JOB_GO_NODIR];
  mark = KmdLogMark();
  st1 = VidSubmit(&R, hCtx2, &k_vidFrameBoard, 100u);
  st2 = VidSubmit(&R, hCtx2, &k_vidFrameBoard, 101u);
  if (P2 != NULL) P2->VidShadPa = savedShad;
  KCHECK(NT_SUCCESS(st1) && NT_SUCCESS(st2) &&
    Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].VidRefused[RKG_VID_JOB_GO_NODIR] == baseRef + 2 &&
    KmdLogCount(mark, "not started:") == 1 && KmdLogFind(mark, "not started:") != NULL,
    "vidJobClaimBit: two no-directory refusals on a fresh VM count 2 and log once: st 0x%08lx/0x%08lx refused %ld "
    "(want %ld), log lines %ld", st1, st2,
    Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].VidRefused[RKG_VID_JOB_GO_NODIR], baseRef + 2,
    KmdLogCount(mark, "not started:"));

  RtlZeroMemory(&bad, sizeof bad);
  bad.Table.Magic = 0xDEADBEEFu;
  bad.Table.Version = RKG_VID_SUB_PRIV_VERSION;
  bad.Table.Unit = RKG_VID_SUB_UNIT_VDPU381;
  bad.Table.Count = 1u;
  baseRej = Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].VidReject[RKG_VID_REJ_MAGIC];
  mark = KmdLogMark();
  RtlZeroMemory(&a, sizeof a);
  a.hContext = hCtx2;
  a.DmaBufferVirtualAddress = BOARD_RESV_START + RKG_RESV_SIZE;
  a.DmaBufferSize = 4096u;
  a.pDmaBufferPrivateData = &bad;
  a.DmaBufferPrivateDataSize = sizeof bad;
  a.DmaBufferUmdPrivateDataSize = sizeof bad;
  a.SubmissionFenceId = 200u;
  stBad1 = RkgDxgkSubmitCommandVirtual(Dev, &a);
  a.SubmissionFenceId = 201u;
  stBad2 = RkgDxgkSubmitCommandVirtual(Dev, &a);
  KCHECK(NT_SUCCESS(stBad1) && NT_SUCCESS(stBad2) &&
    Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].VidReject[RKG_VID_REJ_MAGIC] == baseRej + 2 &&
    KmdLogCount(mark, "deadbeef != 'WKGR'") == 1 && KmdLogFind(mark, "deadbeef != 'WKGR'") != NULL,
    "vidJobClaimField: two bad-magic refusals count 2 and log once: st 0x%08lx/0x%08lx rejected %ld (want %ld), "
    "full line count %ld", stBad1, stBad2, Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0].VidReject[RKG_VID_REJ_MAGIC],
    baseRej + 2, KmdLogCount(mark, "deadbeef != 'WKGR'"));
  if (hCtx2 != NULL) (VOID)RkgDxgkDestroyContext(hCtx2);
  if (cd2.hDevice != NULL) (VOID)RkgDxgkDestroyDevice(cd2.hDevice);
  if (NT_SUCCESS(stp)) (VOID)RkgDxgkDestroyProcess(Dev, cp2.hKmdProcess);

  // RkgVidJobsLog prints the vdec0 summary with all counters.
  RKG_VID_JOB_ENG *E0 = &Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0];
  Dev->Vid.NodeCount = 3;
  E0->VidSubmit = 11; E0->VidSubmitOk = 10; E0->VidJobStart = 9; E0->VidJobDone = 8; E0->VidJobFail = 2;
  E0->VidTimeout = 1; E0->VidQueueDepth = 4; E0->VidPreemptDone = 5; E0->VidLastStatus = 0xABCD;
  for (ULONG i = 0; i < RKG_VID_REJ_TOTAL; i++) E0->VidReject[i] = (i == 0) ? 10 : ((i == 1) ? 5 : 0);
  for (ULONG i = 0; i < RKG_VID_JOB_GO_TOTAL; i++) E0->VidRefused[i] = (i == 0) ? 7 : ((i == 1) ? 5 : 0);
  mark = KmdLogMark();
  RkgVidJobsLog(Dev);
  KCHECK(KmdLogFind(mark, "vdec: jobs: nodes 3, submit 11, ok 10, start 9, done 8, fail 2, timeout 1, reject 15, "
    "nostart 12, queued 4, preempt 5, last 0x0000abcd") != NULL,
    "RkgVidJobsLog summary line: %s",
    KmdLogFind(mark, "vdec: jobs:") ? KmdLogFind(mark, "vdec: jobs:") : "(missing)");
  // The context creation above reset the engine counters/log state; DPC tests use dedicated pending fields.
  for (ULONG e = 0; e < (ULONG)RKG_VID_ENGINE_COUNT; e++) {
    Dev->Vid.Eng[e].VidJobTakeVdec0 = 0;
    Dev->Vid.Eng[e].VidJobTakeMmu[0] = 0;
  }
  Dev->Vid.IrqPendVdec1 = 1;
  dpc0 = (LONG)Dev->Vid.IrqVdec1DpcCount;
  RkgVidJobDpc(Dev);
  KCHECK(Dev->Vid.IrqPendVdec1 == 0 && (LONG)Dev->Vid.IrqVdec1DpcCount == dpc0 + 1,
    "vidVdec1JobDpc takes IrqPendVdec1: pending %ld (want 0), DpcCount %ld (want %ld)",
    Dev->Vid.IrqPendVdec1, (LONG)Dev->Vid.IrqVdec1DpcCount, dpc0 + 1);

  Dev->Vid.IrqPendV121 = 4;
  RkgVidJobDpc(Dev);
  KCHECK(Dev->Vid.IrqPendV121 == 0 && (Dev->Vid.Eng[RKG_VID_ENGINE_VDPU121].VidJobTakeVdec0 & 4) != 0,
    "vidV121JobDpc takes IrqPendV121 and hands it to engine 5: pending %ld, take 0x%lx",
    Dev->Vid.IrqPendV121, (ULONG)Dev->Vid.Eng[RKG_VID_ENGINE_VDPU121].VidJobTakeVdec0);

  Dev->Vid.IrqPendJpgd = 8;
  RkgVidJobDpc(Dev);
  KCHECK(Dev->Vid.IrqPendJpgd == 0 && (Dev->Vid.Eng[RKG_VID_ENGINE_JPEGD].VidJobTakeVdec0 & 8) != 0,
    "vidJpgdJobDpc takes IrqPendJpgd and hands it to engine 6: pending %ld, take 0x%lx",
    Dev->Vid.IrqPendJpgd, (ULONG)Dev->Vid.Eng[RKG_VID_ENGINE_JPEGD].VidJobTakeVdec0);

  for (ULONG c = 0; c < (ULONG)RKG_VID_JPEGE_CORES; c++) {
    Dev->Vid.IrqPendJpege[c] = (LONG)(1u << (c + 1u));
    Dev->Vid.IrqPendJpegeMmu[c] = (LONG)(1u << (c + 4u));
  }
  RkgVidJobDpc(Dev);
  pend = 0u;
  for (ULONG c = 0; c < (ULONG)RKG_VID_JPEGE_CORES; c++) {
    RKG_VID_JOB_ENG *Ej = &Dev->Vid.Eng[RKG_VID_ENGINE_JPEGE0 + c];
    if (Dev->Vid.IrqPendJpege[c] != 0 || Dev->Vid.IrqPendJpegeMmu[c] != 0 ||
        (Ej->VidJobTakeVdec0 & (LONG)(1u << (c + 1u))) == 0 ||
        (Ej->VidJobTakeMmu[0] & (LONG)(1u << (c + 4u))) == 0) pend++;
  }
  KCHECK(pend == 0u, "vidJpegeJobDpc/vidJpegeCoreJobDpc take all 4 cores: %lu bad core(s)", pend);

  Dev->Vid.IrqPendRga3[0] = 1; Dev->Vid.IrqPendRga3[1] = 2;
  Dev->Vid.IrqPendRga3Mmu[0] = 4; Dev->Vid.IrqPendRga3Mmu[1] = 8;
  RkgVidJobDpc(Dev);
  KCHECK(Dev->Vid.IrqPendRga3[0] == 0 && Dev->Vid.IrqPendRga3[1] == 0 &&
    Dev->Vid.IrqPendRga3Mmu[0] == 0 && Dev->Vid.IrqPendRga3Mmu[1] == 0,
    "vidRga3JobDpc/vidRga3CoreJobDpc take both cores: pend %ld/%ld mmu %ld/%ld",
    Dev->Vid.IrqPendRga3[0], Dev->Vid.IrqPendRga3[1], Dev->Vid.IrqPendRga3Mmu[0], Dev->Vid.IrqPendRga3Mmu[1]);

  Dev->Vid.IrqPendIep2 = 0x10; Dev->Vid.IrqPendIep2Mmu = 0x20;
  RkgVidJobDpc(Dev);
  KCHECK(Dev->Vid.IrqPendIep2 == 0 && Dev->Vid.IrqPendIep2Mmu == 0,
    "vidIep2JobDpc takes both pending fields: pend %ld mmu %ld",
    Dev->Vid.IrqPendIep2, Dev->Vid.IrqPendIep2Mmu);
  RkgVidRstDone(Dev, (ULONG)RKG_VID_ENGINE_VDEC1);   // the second engine work item was allocated by vidRstPrepare
  VidRigDown(&R);
  KmdCaseEnd();
}

static VOID TestVdecLogsTmoClampDecErr(VOID)
{
  VID_RIG R;
  PGPU_DEVICE Dev;
  HANDLE hCtx;
  RKG_VID_REG_ENTRY ent[164];
  VID_FRAME F;
  ULONG mark;
  NTSTATUS st;
  RKG_VID_JOB_ENG *E;
  ULONG64 Pa = RKG_VID_WIN_VDEC0_PHYS;
  const ULONG64 TmoAddr = Pa + RKG_VID_JOB_WIN + RKG_VID_JOB_REG_TIMEOUT;
  uint32_t Floor = RkgVidJobTmoFloor();
  LONG wIdx = -1;
  const KSHIM_MMIO_EVENT *ev;
  const uint32_t rawErr[7] = { 0x11111111u, 0x22222222u, 0x33333333u, 0x44444444u, 0x55555555u, 0x66666666u, 0x77777777u };

  KmdCaseBegin("vdec logs: start/switched snapshots, reg032 clamp, decoder error snapshot");
  VidRigUp(&R, &g_VidDrv);
  Dev = R.Dev;
  VidT5SingleDecodeNode(&R);
  (VOID)VidT5AddVdec0Win(Dev);
  E = &Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0];
  kshim_mmio_poke32(Pa + RkgVidMmuBase[0] + RKG_VID_MMU_STATUS, 0x00001111u);
  kshim_mmio_poke32(Pa + RkgVidMmuBase[0] + RKG_VID_MMU_INT_RAWSTAT, 0x00002222u);
  kshim_mmio_poke32(Pa + RkgVidMmuBase[0] + RKG_VID_MMU_INT_MASK, 0x00003333u);
  kshim_mmio_poke32(Pa + RkgVidMmuBase[0] + RKG_VID_MMU_PAGE_FAULT, 0x00004444u);
  kshim_mmio_poke32(Pa + RkgVidMmuBase[0] + RKG_VID_MMU_DTE_ADDR, 0x00005555u);
  kshim_mmio_poke32(Pa + RkgVidMmuBase[1] + RKG_VID_MMU_STATUS, 0x00006666u);
  kshim_mmio_poke32(Pa + RkgVidMmuBase[1] + RKG_VID_MMU_INT_RAWSTAT, 0x00007777u);
  kshim_mmio_poke32(Pa + RkgVidMmuBase[1] + RKG_VID_MMU_INT_MASK, 0x00008888u);
  kshim_mmio_poke32(Pa + RkgVidMmuBase[1] + RKG_VID_MMU_PAGE_FAULT, 0x00009999u);
  kshim_mmio_poke32(Pa + RkgVidMmuBase[1] + RKG_VID_MMU_DTE_ADDR, 0x0000AAAAu);
  for (ULONG i = 0; i < 7u; i++) {
    kshim_mmio_poke32(Pa + RKG_VID_JOB_WIN + RKG_VID_JOB_REG_ERRINFO + 4u * i, rawErr[i]);
  }
  hCtx = VidCtxCreate(&R);
  RtlCopyMemory(ent, k_vidBoardJob32, sizeof ent);
  for (ULONG i = 0; i < 164u; i++) {
    if ((ent[i].Reg & 0xFFFCu) == RKG_VID_JOB_REG_TIMEOUT) ent[i].Value = 0x10u;
  }
  F = k_vidFrameBoard;
  F.Case = "t8-clamp";
  F.Ent = ent;
  F.Fence0 = 40u;
  mark = KmdLogMark();
  st = VidSubmit(&R, hCtx, &F, 40u);
  wIdx = kshim_mmio_find_write(TmoAddr, 0xFFFFFFFFull, 0ul);
  ev = (wIdx >= 0) ? kshim_mmio_trace_at((ULONG)wIdx) : NULL;
  KCHECK(NT_SUCCESS(st) && hCtx != NULL && E->VidJobStart == 1 && E->VidJobBusy == 1 &&
    ev != NULL && ev->Value == Floor && ev->Value != 0x10u &&
    KmdLogFind(mark, "iommu status 0x00001111/0x00006666 raw 0x00002222/0x00007777 mask 0x00003333/0x00008888 "
      "dte 0x00005555/0x0000aaaa") != NULL &&
    KmdLogFind(mark, "page directory switched: dte 0x") != NULL,
    "start/switched logs and reg032 clamp: st 0x%08lx start %ld busy %ld, reg032 write 0x%llx (want floor 0x%08x, not "
    "0x10), start snap %s, switched line %s", st, E->VidJobStart, E->VidJobBusy,
    ev ? (unsigned long long)ev->Value : 0ull, Floor,
    KmdLogFind(mark, "iommu status 0x00001111/0x00006666") ? "present" : "missing",
    KmdLogFind(mark, "page directory switched: dte 0x") ? "present" : "missing");

  mark = KmdLogMark();
  InterlockedExchange(&Dev->Vid.IrqPendVdec0, (LONG)RKG_VID_JOB_ST_DONE);
  RkgVidJobDpc(Dev);
  KCHECK(E->VidJobDone == 1 && E->VidJobBusy == 0 && E->VidRstT0 == 0ull &&
    KmdLogFind(mark, "decoder 0x384-0x39C = 11111111 22222222 33333333 44444444 55555555 66666666 77777777") != NULL,
    "vidDecErrSnap feeds the completion line: done %ld busy %ld RstT0 %llu, line %s", E->VidJobDone, E->VidJobBusy,
    (unsigned long long)E->VidRstT0,
    KmdLogFind(mark, "decoder 0x384-0x39C =") ? KmdLogFind(mark, "decoder 0x384-0x39C =") : "(missing)");
  VidRigDown(&R);
  KmdCaseEnd();
}

static VOID TestVdecJobElapsed(VOID)
{
  VID_RIG R;
  PGPU_DEVICE Dev;
  HANDLE hCtx;
  RKG_VID_JOB_ENG *E;
  ULONG before, after, outRange;
  NTSTATUS st;

  KmdCaseBegin("vdec job elapsed ms and out-of-range");
  VidRigUp(&R, &g_VidDrv);
  Dev = R.Dev;
  VidT5SingleDecodeNode(&R);
  (VOID)VidT5AddVdec0Win(Dev);
  hCtx = VidCtxCreate(&R);
  E = &Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0];
  before = RkgVidJobElapsedMsOf(Dev, (ULONG)RKG_VID_ENGINE_VDEC0);
  st = VidSubmit(&R, hCtx, &k_vidFrameBoard, 61u);
  KCHECK(NT_SUCCESS(st) && E->VidJobBusy == 1, "job started for elapsed test: st 0x%08lx busy %ld", st, E->VidJobBusy);
  kshim_clock_advance_us(250000ull);
  after = RkgVidJobElapsedMsOf(Dev, (ULONG)RKG_VID_ENGINE_VDEC0);
  outRange = RkgVidJobElapsedMsOf(Dev, (ULONG)RKG_VID_ENGINE_COUNT);
  KCHECK(before == 0u && after >= 200u && after <= 300u && outRange == 0u,
    "RkgVidJobElapsedMsOf: before %u (want 0), after 250 ms %u (want 200..300), out-of-range %u (want 0)",
    before, after, outRange);
  InterlockedExchange(&Dev->Vid.IrqPendVdec0, (LONG)RKG_VID_JOB_ST_DONE);
  RkgVidJobDpc(Dev);
  KCHECK(RkgVidJobElapsedMsOf(Dev, (ULONG)RKG_VID_ENGINE_VDEC0) == 0u && E->VidJobBusy == 0,
    "RkgVidJobElapsedMsOf returns 0 after completion: %u, busy %ld",
    RkgVidJobElapsedMsOf(Dev, (ULONG)RKG_VID_ENGINE_VDEC0), E->VidJobBusy);
  VidRigDown(&R);
  KmdCaseEnd();
}

static VOID TestVdecRstPrepare(VOID)
{
  VID_RIG R;
  PGPU_DEVICE Dev;
  HANDLE hCtx;
  NTSTATUS st;
  RKG_VID_JOB_ENG *E1;
  ULONG mark;

  KmdCaseBegin("vdec vidRstPrepare clears stale reset ask and blocked=2 before second engine dispatch");
  VidRigUp(&R, &g_VidDrv);
  Dev = R.Dev;
  hCtx = VidCtxCreate(&R);
  E1 = &Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1];
  E1->VidJobBlocked = 2;
  E1->VidResetAsk = 1;
  mark = KmdLogMark();
  st = VidSubmit(&R, hCtx, &k_vidFrameBoard, 50u);
  UNREFERENCED_PARAMETER(mark);
  KCHECK(NT_SUCCESS(st) && E1->VidJobBlocked == 0 && E1->VidResetAsk == 0,
    "vidRstPrepare on second engine: st 0x%08lx blocked %ld (want 0), resetAsk %ld (want 0)",
    st, E1->VidJobBlocked, E1->VidResetAsk);
  RkgVidRstDone(Dev, (ULONG)RKG_VID_ENGINE_VDEC1);
  VidRigDown(&R);
  KmdCaseEnd();
}

static BOOLEAN VidT8WinWr(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  ULONG64 Base = (Pa >= RKG_VID_WIN_VDEC1_PHYS && Pa < RKG_VID_WIN_VDEC1_PHYS + RKG_VID_WIN_VDEC1_LEN)
    ? RKG_VID_WIN_VDEC1_PHYS : RKG_VID_WIN_VDEC0_PHYS;
  ULONG Off = (ULONG)(Pa - Base);

  UNREFERENCED_PARAMETER(Ctx);
  UNREFERENCED_PARAMETER(Width);
  if (Off >= 0x700u && Off < 0x780u) {
    ULONG GrpBase = (Off < 0x740u) ? 0x700u : 0x740u;
    if (Off - GrpBase == RKG_VID_MMU_COMMAND) {
      ULONG St = kshim_mmio_peek32(Base + (ULONG64)(GrpBase + RKG_VID_MMU_STATUS));
      switch ((uint32_t)Value) {
      case RKG_VID_MMU_CMD_ON:        St |= RKG_VID_MMU_ST_PAGING; break;
      case RKG_VID_MMU_CMD_OFF:       St &= ~RKG_VID_MMU_ST_PAGING; break;
      case RKG_VID_MMU_CMD_STALL:     St |= RKG_VID_MMU_ST_STALL; break;
      case RKG_VID_MMU_CMD_UNSTALL:   St &= ~RKG_VID_MMU_ST_STALL; break;
      case RKG_VID_MMU_CMD_FLT_DONE:  St &= ~RKG_VID_MMU_ST_FAULT; break;
      case RKG_VID_MMU_CMD_FORCE_RST: St = 0u; break;
      default: break;
      }
      kshim_mmio_poke32(Base + (ULONG64)(GrpBase + RKG_VID_MMU_STATUS), St);
      return FALSE;
    }
  }
  return TRUE;
}

static volatile UCHAR *VidT8AddWin(PGPU_DEVICE Dev, BOOLEAN Vdec1)
{
  volatile UCHAR *Win = kshim_mmio_add(Vdec1 ? "vdec1t8" : "vdec0t8",
    Vdec1 ? RKG_VID_WIN_VDEC1_PHYS : RKG_VID_WIN_VDEC0_PHYS,
    Vdec1 ? RKG_VID_WIN_VDEC1_LEN : RKG_VID_WIN_VDEC0_LEN, NULL, VidT8WinWr, NULL);
  if (Vdec1) {
    Dev->Vid.Vdec1 = Win;
    Dev->Vid.Vdec1Phys.QuadPart = (LONGLONG)RKG_VID_WIN_VDEC1_PHYS;
    Dev->Vid.Vdec1Len = RKG_VID_WIN_VDEC1_LEN;
    Dev->Vid.HaveVdec1 = TRUE;
  } else {
    Dev->Vid.Vdec0 = Win;
    Dev->Vid.Vdec0Phys.QuadPart = (LONGLONG)RKG_VID_WIN_VDEC0_PHYS;
    Dev->Vid.Vdec0Len = RKG_VID_WIN_VDEC0_LEN;
    Dev->Vid.HaveWindow = TRUE;
  }
  return Win;
}

static VOID TestVdecMultiHeldAndOrderFallback(VOID)
{
  VID_RIG R;
  PGPU_DEVICE Dev;
  RKG_VID_JOB_ENG *E0, *E1;
  RKG_VID_MC_NODE *M;
  HANDLE c[9];
  ULONG mark, n0, n1;
  NTSTATUS st[12];
  UINT got60 = 0u, got61 = 0u;

  KmdCaseBegin("vdec multicore: dispatch log, PairStart, held order stats, OrderFindCtx fallback");
  VidRigUp(&R, &g_VidDrv);
  Dev = R.Dev;
  E0 = &Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0];
  E1 = &Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1];
  M = &Dev->Vid.McNode[RKG_VID_NODE_DECODE];
  volatile UCHAR *w0 = VidT8AddWin(Dev, FALSE);
  volatile UCHAR *w1 = VidT8AddWin(Dev, TRUE);
  HANDLE h1 = VidCtxCreate(&R);
  HANDLE h2 = VidCtxCreate(&R);
  KCHECK(w0 != NULL && w1 != NULL && M->Ready != 0 && h1 != NULL && h2 != NULL,
    "two decode windows and node 1 order table ready: w0 %p w1 %p M->Ready %ld hCtx %p/%p",
    (PVOID)w0, (PVOID)w1, M->Ready, h1, h2);
  mark = KmdLogMark();
  st[0] = VidSubmit(&R, h1, &k_vidFrameBoard, 60u);
  st[1] = VidSubmit(&R, h2, &k_vidFrameBoard, 61u);
  KCHECK(NT_SUCCESS(st[0]) && NT_SUCCESS(st[1]) && E0->VidJobBusy == 1 && E1->VidJobBusy == 1 &&
    E0->VidQueueDepth == 1 && E1->VidQueueDepth == 1 && M->Count == 2 &&
    M->Cnt.PairStart >= 1u && M->DbgShown >= 2 &&
    KmdLogFind(mark, "node 1 dispatch 1:") != NULL && KmdLogFind(mark, "node 1 dispatch 2:") != NULL,
    "two jobs dispatch to both cores: st 0x%08lx/0x%08lx busy %ld/%ld depth %ld/%ld count %ld, PairStart %u "
    "(want >=1), DbgShown %ld (want >=2), dispatch lines %s/%s", st[0], st[1], E0->VidJobBusy, E1->VidJobBusy,
    E0->VidQueueDepth, E1->VidQueueDepth, M->Count, M->Cnt.PairStart, M->DbgShown,
    KmdLogFind(mark, "node 1 dispatch 1:") ? "present" : "missing",
    KmdLogFind(mark, "node 1 dispatch 2:") ? "present" : "missing");

  InterlockedExchange(&Dev->Vid.IrqPendVdec1, (LONG)RKG_VID_JOB_ST_DONE);
  RkgVidJobDpc(Dev);
  KCHECK(E1->VidJobDone == 1 && E1->VidJobBusy == 0 && M->Count == 2 &&
    M->Cnt.OrderHeld >= 1u && M->Cnt.OrderHeldMax >= 1u,
    "second core completes first: done %ld busy %ld, M->Count %ld (want 2 held), OrderHeld %u OrderHeldMax %u "
    "(want >=1)", E1->VidJobDone, E1->VidJobBusy, M->Count, M->Cnt.OrderHeld, M->Cnt.OrderHeldMax);

  // Deferred page fault on the second core: vidJobFinishMc's vidMcPfScan reports it after the completions.
  E1->VidPfIova = 0x12345000u;
  E1->VidPfGroup = 0u;
  E1->VidPfKind = 0u;
  E1->VidPfWrite = 1u;
  E1->VidPfFence = 60u;
  E1->VidPfProcess = NULL;
  E1->VidPfShadPa = 0ull;
  E1->VidPfRootPa = 0ull;
  InterlockedExchange(&E1->VidPfPending, 1);
  LONG pfRep0 = E1->VidPfReported;
  UINT gotPf = 0u, gotPfFence = 0u, gotPfNode = 99u;
  n0 = KmdNotifyCount();
  InterlockedExchange(&Dev->Vid.IrqPendVdec0, (LONG)RKG_VID_JOB_ST_DONE);
  RkgVidJobDpc(Dev);
  n1 = KmdNotifyCount();
  for (ULONG i = n0; i < n1; i++) {
    const DXGKARGCB_NOTIFY_INTERRUPT_DATA *d = KmdNotifyAt(i);
    if (d != NULL && d->InterruptType == DXGK_INTERRUPT_DMA_COMPLETED) {
      if (d->DmaCompleted.NodeOrdinal == RKG_VID_NODE_DECODE && d->DmaCompleted.SubmissionFenceId == 60u) got60++;
      if (d->DmaCompleted.NodeOrdinal == RKG_VID_NODE_DECODE && d->DmaCompleted.SubmissionFenceId == 61u) got61++;
    }
    if (d != NULL && d->InterruptType == DXGK_INTERRUPT_DMA_PAGE_FAULTED) {
      gotPf++; gotPfFence = d->DmaPageFaulted.FaultedFenceId; gotPfNode = d->DmaPageFaulted.NodeOrdinal;
    }
  }
  KCHECK(E0->VidJobDone == 1 && E0->VidJobBusy == 0 && M->Count == 0 && got60 == 1u && got61 == 1u &&
    E1->VidPfPending == 0 && E1->VidPfReported == pfRep0 + 1 && gotPf == 1u && gotPfNode == RKG_VID_NODE_DECODE &&
    gotPfFence == 61u,
    "head completes, both fences report and vidMcPfScan reports the deferred fault: done %ld busy %ld M->Count %ld, "
    "fence60 %u fence61 %u, pending %ld (want 0), reported %ld (want %ld), page fault notify %u node %u fence %u",
    E0->VidJobDone, E0->VidJobBusy, M->Count, got60, got61, E1->VidPfPending, E1->VidPfReported, pfRep0 + 1,
    gotPf, gotPfNode, gotPfFence);

  for (ULONG i = 0; i < 9u; i++) {
    c[i] = VidCtxCreate(&R);
    if (c[i] == NULL) st[2 + i] = STATUS_UNSUCCESSFUL;
  }
  VidNodeToF1(&R);
  mark = KmdLogMark();
  for (ULONG i = 0; i < 8u; i++) st[2 + i] = VidSubmit(&R, c[i], &k_vidFrameBoard, 100u + i);
  KCHECK(E0->VidQueueDepth == 4 && E1->VidQueueDepth == 4 && M->Ctx.Ent[0].Count != 0u,
    "8 contexts in F1 fill both cores and the binding table: depth %ld/%ld, slot0 count %u",
    E0->VidQueueDepth, E1->VidQueueDepth, M->Ctx.Ent[0].Count);
  st[10] = VidSubmit(&R, c[8], &k_vidFrameBoard, 120u);
  LONG d0a = E0->VidQueueDepth, d1a = E1->VidQueueDepth;
  st[11] = VidSubmit(&R, c[8], &k_vidFrameBoard, 121u);
  LONG d0b = E0->VidQueueDepth, d1b = E1->VidQueueDepth;
  KCHECK(NT_SUCCESS(st[10]) && NT_SUCCESS(st[11]) && d0a == 5 && d1a == 4 && d0b == 6 && d1b == 4,
    "binding table full: OrderFindCtx keeps the 9th context on its first engine: after 1st %ld/%ld (want 5/4), "
    "after 2nd %ld/%ld (want 6/4)", d0a, d1a, d0b, d1b);
  UNREFERENCED_PARAMETER(mark);
  RkgVidRstDone(Dev, (ULONG)RKG_VID_ENGINE_VDEC1);
  VidRigDown(&R);
  KmdCaseEnd();
}

static VOID TestVdecMultiPreemptTakeAndHeld(VOID)
{
  VID_RIG R;
  PGPU_DEVICE Dev;
  RKG_VID_JOB_ENG *E0, *E1;
  RKG_VID_MC_NODE *M;
  HANDLE h1, h2;
  NTSTATUS st[4], stp;
  ULONG n0, n1;
  LONG dropped0;
  UINT gotPre = 0u, preNode = 99u, preFence = 0u;
  LONG busy0;

  KmdCaseBegin("vdec multicore preemption: queues taken, interval noted, dropped jobs reported");
  VidRigUp(&R, &g_VidDrv);
  Dev = R.Dev;
  E0 = &Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0];
  E1 = &Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1];
  M = &Dev->Vid.McNode[RKG_VID_NODE_DECODE];
  VidNodeToF1(&R);
  h1 = VidCtxCreate(&R);
  h2 = VidCtxCreate(&R);
  st[0] = VidSubmit(&R, h1, &k_vidFrameBoard, 70u);
  st[1] = VidSubmit(&R, h1, &k_vidFrameBoard, 71u);
  st[2] = VidSubmit(&R, h2, &k_vidFrameBoard, 72u);
  KCHECK(NT_SUCCESS(st[0]) && NT_SUCCESS(st[1]) && NT_SUCCESS(st[2]) &&
    E0->VidQueueDepth == 2 && E1->VidQueueDepth == 1 && M->Count == 3,
    "queued in F1 for preemption: st 0x%08lx/0x%08lx/0x%08lx depth %ld/%ld order count %ld",
    st[0], st[1], st[2], E0->VidQueueDepth, E1->VidQueueDepth, M->Count);
  n0 = KmdNotifyCount();
  dropped0 = E0->VidPreemptDropped;
  stp = RkgVidPreempt(Dev, RKG_VID_NODE_DECODE, 71u, 0u);
  n1 = KmdNotifyCount();
  for (ULONG i = n0; i < n1; i++) {
    const DXGKARGCB_NOTIFY_INTERRUPT_DATA *d = KmdNotifyAt(i);
    if (d != NULL && d->InterruptType == DXGK_INTERRUPT_DMA_PREEMPTED) {
      gotPre++; preNode = d->DmaPreempted.NodeOrdinal; preFence = d->DmaPreempted.PreemptionFenceId;
    }
  }
  KCHECK(NT_SUCCESS(stp) && M->Ask == 0 && M->AskFence == 0 &&
    M->PreemptFirst == 71 && M->PreemptLast == 72 &&
    E0->VidQueueDepth == 0 && E1->VidQueueDepth == 0 && M->Count == 0 &&
    E0->VidPreemptDropped == dropped0 + 3 && gotPre == 1u && preNode == RKG_VID_NODE_DECODE &&
    preFence == 71u,
    "preempt on idle two-core node: st 0x%08lx ask %ld fence %ld interval %ld..%ld (want 71..72), depth %ld/%ld "
    "count %ld, dropped %ld (want %ld), notify %u node %u fence %u", stp, M->Ask, M->AskFence, M->PreemptFirst,
    M->PreemptLast, E0->VidQueueDepth, E1->VidQueueDepth, M->Count, E0->VidPreemptDropped, dropped0 + 3, gotPre,
    preNode, preFence);
  VidRigDown(&R);
  KmdCaseEnd();

  KmdCaseBegin("vdec multicore preemption: held result taken with queued head");
  VidRigUp(&R, &g_VidDrv);
  Dev = R.Dev;
  E0 = &Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0];
  E1 = &Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1];
  M = &Dev->Vid.McNode[RKG_VID_NODE_DECODE];
  (VOID)VidT8AddWin(Dev, FALSE);
  (VOID)VidT8AddWin(Dev, TRUE);
  h1 = VidCtxCreate(&R);
  h2 = VidCtxCreate(&R);
  st[0] = VidSubmit(&R, h1, &k_vidFrameBoard, 80u);
  st[1] = VidSubmit(&R, h2, &k_vidFrameBoard, 81u);
  InterlockedExchange(&Dev->Vid.IrqPendVdec1, (LONG)RKG_VID_JOB_ST_DONE);
  RkgVidJobDpc(Dev);
  busy0 = E0->VidJobBusy;
  InterlockedExchange(&E0->VidJobBusy, 0);          // both engines now look idle: head queued + second result held
  n0 = KmdNotifyCount();
  dropped0 = E0->VidPreemptDropped;
  stp = RkgVidPreempt(Dev, RKG_VID_NODE_DECODE, 80u, 0u);
  n1 = KmdNotifyCount();
  gotPre = 0u; preNode = 99u; preFence = 0u;
  for (ULONG i = n0; i < n1; i++) {
    const DXGKARGCB_NOTIFY_INTERRUPT_DATA *d = KmdNotifyAt(i);
    if (d != NULL && d->InterruptType == DXGK_INTERRUPT_DMA_PREEMPTED) {
      gotPre++; preNode = d->DmaPreempted.NodeOrdinal; preFence = d->DmaPreempted.PreemptionFenceId;
    }
  }
  KCHECK(NT_SUCCESS(st[0]) && NT_SUCCESS(st[1]) && busy0 == 1 && NT_SUCCESS(stp) &&
    M->Ask == 0 && M->AskFence == 0 && M->PreemptFirst == 80 && M->PreemptLast == 81 &&
    E0->VidQueueDepth == 0 && E1->VidQueueDepth == 0 && M->Count == 0 &&
    E0->VidPreemptDropped == dropped0 + 2 && gotPre == 1u && preNode == RKG_VID_NODE_DECODE &&
    preFence == 80u,
    "preempt takes queued head and held result: st 0x%08lx/0x%08lx headBusy %ld preempt 0x%08lx ask %ld interval "
    "%ld..%ld (want 80..81), depth %ld/%ld count %ld (want 0), dropped %ld (want %ld), notify %u fence %u",
    st[0], st[1], busy0, stp, M->Ask, M->PreemptFirst, M->PreemptLast, E0->VidQueueDepth, E1->VidQueueDepth,
    M->Count, E0->VidPreemptDropped, dropped0 + 2, gotPre, preFence);
  RkgVidRstDone(Dev, (ULONG)RKG_VID_ENGINE_VDEC1);
  VidRigDown(&R);
  KmdCaseEnd();
}

static VOID TestVdecResetPaths(VOID)
{
  VID_RIG R;
  PGPU_DEVICE Dev;
  RKG_VID_JOB_ENG *E0;
  HANDLE hCtx;
  NTSTATUS st;
  ULONG lastAborted = 0u, mark, n0, n1;
  UINT got = 0u;
  LONG rec0;

  // 1) RkgVidRecoverEngine on a two-engine node in F1 purges both queues and returns LastAborted.
  KmdCaseBegin("vdec RkgVidRecoverEngine purges two-engine node queues");
  VidRigUp(&R, &g_VidDrv);
  Dev = R.Dev;
  E0 = &Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0];
  hCtx = VidCtxCreate(&R);
  VidNodeToF1(&R);
  st = VidSubmit(&R, hCtx, &k_vidFrameBoard, 90u);
  NTSTATUS st2 = VidSubmit(&R, hCtx, &k_vidFrameBoard, 91u);
  LONG d0 = E0->VidQueueDepth;
  LONG d1 = Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1].VidQueueDepth;
  n0 = KmdNotifyCount();
  rec0 = E0->VidRecover;
  NTSTATUS stR = RkgVidRecoverEngine(Dev, (ULONG)RKG_VID_ENGINE_VDEC0, RKG_VID_RST_WHY_SYSTEM, &lastAborted);
  n1 = KmdNotifyCount();
  got = 0u;
  for (ULONG i = n0; i < n1; i++) {
    const DXGKARGCB_NOTIFY_INTERRUPT_DATA *d = KmdNotifyAt(i);
    if (d != NULL && d->InterruptType == DXGK_INTERRUPT_DMA_COMPLETED &&
        d->DmaCompleted.NodeOrdinal == RKG_VID_NODE_DECODE) got++;
  }
  KCHECK(NT_SUCCESS(st) && NT_SUCCESS(st2) && d0 + d1 == 2 && NT_SUCCESS(stR) &&
    E0->VidQueueDepth == 0 && Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1].VidQueueDepth == 0 &&
    got == 2u && lastAborted >= 90u && lastAborted <= 91u,
    "RkgVidRecoverEngine two-engine purge: st 0x%08lx/0x%08lx depth before %ld+%ld (want 2), result 0x%08lx depth "
    "after %ld/%ld (want 0), completions %u (want 2), lastAborted %lu (want 90..91)",
    st, st2, d0, d1, stR, E0->VidQueueDepth, Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1].VidQueueDepth, got, lastAborted);
  UNREFERENCED_PARAMETER(rec0);
  RkgVidRstDone(Dev, (ULONG)RKG_VID_ENGINE_VDEC1);
  VidRigDown(&R);
  KmdCaseEnd();

  // 2) RkgVidTdrReset clears VidRstLastFail, disarms the timer and purges non-running engines.
  KmdCaseBegin("vdec RkgVidTdrReset clears fail/timer and purges queues");
  VidRigUp(&R, &g_VidDrv);
  Dev = R.Dev;
  VidT5SingleDecodeNode(&R);
  E0 = &Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0];
  hCtx = VidCtxCreate(&R);
  VidNodeToF1(&R);
  (VOID)VidSubmit(&R, hCtx, &k_vidFrameBoard, 92u);
  E0->VidRstLastFail = 1;
  E0->VidRstT0 = 0x12345ull;
  E0->VidResetAsk = 1;
  n0 = KmdNotifyCount();
  mark = KmdLogMark();
  RkgVidTdrReset(Dev);
  n1 = KmdNotifyCount();
  got = 0u;
  for (ULONG i = n0; i < n1; i++) {
    const DXGKARGCB_NOTIFY_INTERRUPT_DATA *d = KmdNotifyAt(i);
    if (d != NULL && d->InterruptType == DXGK_INTERRUPT_DMA_COMPLETED &&
        d->DmaCompleted.SubmissionFenceId == 92u) got++;
  }
  KCHECK(E0->VidQueueDepth == 0 && E0->VidRstLastFail == 0 && E0->VidRstT0 == 0ull && got == 1u,
    "RkgVidTdrReset: depth %ld (want 0), VidRstLastFail %ld (want 0), RstT0 %llu (want 0), fence92 completions %u",
    E0->VidQueueDepth, E0->VidRstLastFail, (unsigned long long)E0->VidRstT0, got);
  UNREFERENCED_PARAMETER(mark);
  VidRigDown(&R);
  KmdCaseEnd();

  // 3) RkgVidSlowReset purges a non-running engine's queue.
  KmdCaseBegin("vdec RkgVidSlowReset purges queues");
  VidRigUp(&R, &g_VidDrv);
  Dev = R.Dev;
  VidT5SingleDecodeNode(&R);
  E0 = &Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0];
  hCtx = VidCtxCreate(&R);
  VidNodeToF1(&R);
  (VOID)VidSubmit(&R, hCtx, &k_vidFrameBoard, 93u);
  E0->VidRstT0 = 777ull;
  n0 = KmdNotifyCount();
  RkgVidSlowReset(Dev);
  n1 = KmdNotifyCount();
  got = 0u;
  for (ULONG i = n0; i < n1; i++) {
    const DXGKARGCB_NOTIFY_INTERRUPT_DATA *d = KmdNotifyAt(i);
    if (d != NULL && d->InterruptType == DXGK_INTERRUPT_DMA_COMPLETED &&
        d->DmaCompleted.SubmissionFenceId == 93u) got++;
  }
  KCHECK(E0->VidQueueDepth == 0 && E0->VidRstT0 == 0ull && got == 1u,
    "RkgVidSlowReset: depth %ld (want 0), RstT0 %llu (want 0), fence93 completions %u (want 1)",
    E0->VidQueueDepth, (unsigned long long)E0->VidRstT0, got);
  VidRigDown(&R);
  KmdCaseEnd();

  // 4) RkgVidTdrRestart False clears blocked and resumes a queued job; True marks broken and purges.
  KmdCaseBegin("vdec RkgVidTdrRestart resume and failed paths");
  VidRigUp(&R, &g_VidDrv);
  Dev = R.Dev;
  VidT5SingleDecodeNode(&R);
  (VOID)VidT8AddWin(Dev, FALSE);
  E0 = &Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0];
  hCtx = VidCtxCreate(&R);
  E0->VidJobBlocked = 1;
  E0->VidResetAsk = 1;
  st = VidSubmit(&R, hCtx, &k_vidFrameBoard, 94u);
  LONG dq = E0->VidQueueDepth;
  RkgVidTdrRestart(Dev, FALSE);
  KCHECK(NT_SUCCESS(st) && dq == 1 && E0->VidJobBlocked == 0 && E0->VidResetAsk == 0 &&
    E0->VidJobStart == 1 && E0->VidJobBusy == 1,
    "RkgVidTdrRestart(FALSE) resumes: st 0x%08lx depth before %ld, blocked %ld (want 0), resetAsk %ld (want 0), "
    "start %ld (want 1), busy %ld (want 1)", st, dq, E0->VidJobBlocked, E0->VidResetAsk, E0->VidJobStart,
    E0->VidJobBusy);
  InterlockedExchange(&Dev->Vid.IrqPendVdec0, (LONG)RKG_VID_JOB_ST_DONE);
  RkgVidJobDpc(Dev);
  VidRigDown(&R);
  KmdCaseEnd();

  KmdCaseBegin("vdec RkgVidTdrRestart failed marks engines broken and purges");
  VidRigUp(&R, &g_VidDrv);
  Dev = R.Dev;
  VidT5SingleDecodeNode(&R);
  E0 = &Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0];
  hCtx = VidCtxCreate(&R);
  E0->VidResetAsk = 1;
  st = VidSubmit(&R, hCtx, &k_vidFrameBoard, 95u);
  rec0 = E0->VidRecoverFail;
  n0 = KmdNotifyCount();
  RkgVidTdrRestart(Dev, TRUE);
  n1 = KmdNotifyCount();
  got = 0u;
  for (ULONG i = n0; i < n1; i++) {
    const DXGKARGCB_NOTIFY_INTERRUPT_DATA *d = KmdNotifyAt(i);
    if (d != NULL && d->InterruptType == DXGK_INTERRUPT_DMA_COMPLETED &&
        d->DmaCompleted.SubmissionFenceId == 95u) got++;
  }
  KCHECK(NT_SUCCESS(st) && Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].State == RKG_VID_ST_BROKEN &&
    E0->VidJobBlocked == 1 && E0->VidRecoverFail == rec0 + 1 && E0->VidQueueDepth == 0 && got == 1u,
    "RkgVidTdrRestart(TRUE): state %lu (want broken %u), blocked %ld (want 1), recoverFail %ld (want %ld), depth %ld "
    "(want 0), fence95 completions %u (want 1)", Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].State, (ULONG)RKG_VID_ST_BROKEN,
    E0->VidJobBlocked, E0->VidRecoverFail, rec0 + 1, E0->VidQueueDepth, got);
  VidRigDown(&R);
  KmdCaseEnd();
}

static VOID TestVdecVencResultPut(VOID)
{
  VID_RIG R;
  PGPU_DEVICE Dev;
  HANDLE hEncCtx = NULL;
  RKG_VID_CTX_PRIV cpriv;
  DXGKARG_CREATECONTEXT cc;
  static RKG_VID_SUB_ENC_PRIV epriv;
  DXGKARG_SUBMITCOMMANDVIRTUAL a;
  NTSTATUS stCtx, stSub;
  rkgpu_video_enc_result Out;
  uint32_t found;
  const uint64_t seq = 0x1122334455667788ull;

  KmdCaseBegin("vdec vidEngVencResultPut/vidEngVencSnapOf writes encode result ring");
  VidRigUp(&R, &g_VidDrv);
  Dev = R.Dev;
  Dev->Vid.Unit[RKG_VID_UNIT_VENC0].Enable = 1u;
  Dev->Vid.Unit[RKG_VID_UNIT_VENC0].State = RKG_VID_ST_OK;
  Dev->Vid.Unit[RKG_VID_UNIT_VENC1].Enable = 0u;
  RkgVidUnitSetRunning(Dev, RKG_VID_UNIT_VENC0, TRUE);
  RkgLockAcquire(&Dev->CtlLock);
  RkgVidNodesSet(Dev);
  RkgLockRelease(&Dev->CtlLock);
  ULONG encNode = (ULONG)RkgVidJobNodeOfEngine(RkgVidNodeTableGet(Dev), RKG_VID_ENGINE_VENC0);
  RKG_VID_SUB_ENC_PRIV *p = &epriv;
  RtlZeroMemory(p, sizeof epriv);
  p->Table.Magic = RKG_VID_SUB_PRIV_MAGIC;
  p->Table.Version = RKG_VID_SUB_PRIV_VERSION;
  p->Table.Unit = RKG_VID_SUB_UNIT_VEPU580;
  p->Table.Count = 0u;
  p->UserSeq = seq;
  RtlZeroMemory(&cpriv, sizeof cpriv);
  cpriv.Magic = RKG_VID_CTX_PRIV_MAGIC;
  cpriv.Version = RKG_VID_CTX_PRIV_VERSION;
  cpriv.Unit = RKG_VID_SUB_UNIT_VEPU580;
  RtlZeroMemory(&cc, sizeof cc);
  cc.NodeOrdinal = encNode;
  cc.pPrivateDriverData = &cpriv;
  cc.PrivateDriverDataSize = sizeof cpriv;
  stCtx = RkgDxgkCreateContext(R.hDevice, &cc);
  hEncCtx = cc.hContext;
  if (hEncCtx != NULL) R.hCtx[R.Ctx++] = hEncCtx;
  RtlZeroMemory(&a, sizeof a);
  a.hContext = hEncCtx;
  a.DmaBufferVirtualAddress = BOARD_RESV_START + RKG_RESV_SIZE;
  a.DmaBufferSize = 0u;
  a.pDmaBufferPrivateData = p;
  a.DmaBufferPrivateDataSize = sizeof epriv;
  a.DmaBufferUmdPrivateDataSize = sizeof epriv;
  a.SubmissionFenceId = 210u;
  stSub = (hEncCtx != NULL) ? RkgDxgkSubmitCommandVirtual(Dev, &a) : STATUS_UNSUCCESSFUL;
  RtlZeroMemory(&Out, sizeof Out);
  found = RkgVidEncResGet(Dev, (PRKG_CONTEXT)hEncCtx, seq, &Out);
  KCHECK(encNode != RKG_VID_NODE_3D && NT_SUCCESS(stCtx) && hEncCtx != NULL && NT_SUCCESS(stSub) &&
    found == 1u && Out.UserSeq == seq && Out.Fence == 210u && Out.Verdict == RKG_VID_JOB_DONE &&
    Out.ReadOk == 0u && Out.Size == (uint32_t)sizeof(Out) && Out.Version == RKGPU_VIDEO_ENC_RESULT_VERSION &&
    Dev->Vid.Eng[RKG_VID_ENGINE_VENC0].VidJobDone == 1,
    "encode result ring after noexec job: encNode %u stCtx 0x%08lx stSub 0x%08lx found %u seq 0x%llx fence %u "
    "verdict %u readOk %u size %u version %u done %ld", encNode, stCtx, stSub, found,
    (unsigned long long)Out.UserSeq, Out.Fence, Out.Verdict, Out.ReadOk, Out.Size, Out.Version,
    Dev->Vid.Eng[RKG_VID_ENGINE_VENC0].VidJobDone);
  RkgVidRstDone(Dev, (ULONG)RKG_VID_ENGINE_VDEC1);
  VidRigDown(&R);
  KmdCaseEnd();
}

static VOID TestVdecPreemptGate(VOID)
{
  VID_RIG R;
  PGPU_DEVICE Dev;
  RKG_VID_JOB_ENG *E;
  HANDLE hCtx;
  NTSTATUS st;
  ULONG n0, n1;
  LONG done0, drop0;
  UINT got = 0u, fence = 0u;

  KmdCaseBegin("vdec vidJobPreemptGateLocked answers preempt before starting a queued job");
  VidRigUp(&R, &g_VidDrv);
  Dev = R.Dev;
  VidT5SingleDecodeNode(&R);
  (VOID)VidT8AddWin(Dev, FALSE);
  hCtx = VidCtxCreate(&R);
  E = &Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0];
  InterlockedExchange(&E->VidPreemptFence, 88);
  InterlockedExchange(&E->VidPreemptAsk, 1);
  done0 = E->VidPreemptDone;
  drop0 = E->VidPreemptDropped;
  n0 = KmdNotifyCount();
  st = VidSubmit(&R, hCtx, &k_vidFrameBoard, 96u);
  n1 = KmdNotifyCount();
  for (ULONG i = n0; i < n1; i++) {
    const DXGKARGCB_NOTIFY_INTERRUPT_DATA *d = KmdNotifyAt(i);
    if (d != NULL && d->InterruptType == DXGK_INTERRUPT_DMA_PREEMPTED) {
      got++; fence = d->DmaPreempted.PreemptionFenceId;
    }
  }
  KCHECK(NT_SUCCESS(st) && E->VidJobStart == 0 && E->VidJobBusy == 0 && E->VidQueueDepth == 0 &&
    E->VidPreemptAsk == 0 && E->VidPreemptFence == 0 && E->VidPreemptDone == done0 + 1 &&
    E->VidPreemptDropped == drop0 + 1 && got == 1u && fence == 88u,
    "preempt gate stops the pump: st 0x%08lx start %ld (want 0), busy %ld, depth %ld, ask %ld, fence %ld, "
    "done %ld (want %ld), dropped %ld (want %ld), notify %u fence %u", st, E->VidJobStart, E->VidJobBusy,
    E->VidQueueDepth, E->VidPreemptAsk, E->VidPreemptFence, E->VidPreemptDone, done0 + 1, E->VidPreemptDropped,
    drop0 + 1, got, fence);
  VidRigDown(&R);
  KmdCaseEnd();
}

static volatile LONG g_VidRtpmCbCount;
static volatile LONG g_VidRtpmCbComp;

static VOID APIENTRY CALLBACK VidRtpmStopCb(IN_CONST_HANDLE hAdapter, UINT ComponentIndex)
{
  UNREFERENCED_PARAMETER(hAdapter);
  InterlockedIncrement(&g_VidRtpmCbCount);
  InterlockedExchange(&g_VidRtpmCbComp, (LONG)ComponentIndex);
}

static VOID TestVideoRtpmHelpers(VOID)
{
  VID_RIG R;
  PGPU_DEVICE Dev;
  RKG_VID_RTPM *Rp;
  RKG_VID_RTPM_SNAP Snap;
  RKG_VID_JOB_ENG *E0, *E1;
  HANDLE savedDevHandle;
  VOID (APIENTRY *savedComplete)(IN_CONST_HANDLE, UINT);
  ULONG K, mark, mark2;
  ULONG64 pend;
  LONG calls0, skips0, busyRef0;
  uint32_t ref0;
  UINT runs;

  KmdCaseBegin("video_rtpm: quiet, stop complete, state fill, order, release, idle timers/cancel, refuse");
  VidRigUp(&R, &g_VidDrv);
  Dev = R.Dev;
  Rp = &Dev->Vid.Rtpm;
  K = R.Comp;
  E0 = &Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0];
  E1 = &Dev->Vid.Eng[RKG_VID_ENGINE_VDEC1];
  RkgVidJobInit(Dev);

  // 1) RkgVidSeqQuiet：只有"切换中且静默"为 1
  InterlockedExchange(&Dev->Vid.RtpmSwitching, 0);
  InterlockedExchange(&Dev->Vid.RtpmQuiet, 0);
  BOOLEAN q00 = RkgVidSeqQuiet(Dev) != 0u;
  InterlockedExchange(&Dev->Vid.RtpmSwitching, 1);
  BOOLEAN q10 = RkgVidSeqQuiet(Dev) != 0u;
  InterlockedExchange(&Dev->Vid.RtpmSwitching, 0);
  InterlockedExchange(&Dev->Vid.RtpmQuiet, 1);
  BOOLEAN q01 = RkgVidSeqQuiet(Dev) != 0u;
  InterlockedExchange(&Dev->Vid.RtpmSwitching, 1);
  BOOLEAN q11 = RkgVidSeqQuiet(Dev) != 0u;
  InterlockedExchange(&Dev->Vid.RtpmSwitching, 0);
  InterlockedExchange(&Dev->Vid.RtpmQuiet, 0);
  KCHECK(!q00 && !q10 && !q01 && q11,
    "RkgVidSeqQuiet truth table 00/10/01/11 -> %u/%u/%u/%u (want 0/0/0/1)",
    (UINT)q00, (UINT)q10, (UINT)q01, (UINT)q11);

  // 2) RkgVidRtpmStopComplete：PmState 2 调完成回调并计数；PmState 3 只清标记并计跳过
  savedDevHandle = Dev->DxgkDeviceHandle;
  savedComplete = Dev->Iface.DxgkCbCompleteFStateTransition;
  Dev->DxgkDeviceHandle = (HANDLE)(ULONG_PTR)0xBEEF;
  Dev->Iface.DxgkCbCompleteFStateTransition = VidRtpmStopCb;
  Dev->Vid.RtpmPmState = 2;
  InterlockedExchange(&Dev->Vid.RtpmSysPending[K], 1);
  calls0 = Dev->Vid.RtpmStopCall;
  skips0 = Dev->Vid.RtpmStopSkip;
  InterlockedExchange(&g_VidRtpmCbCount, 0);
  InterlockedExchange(&g_VidRtpmCbComp, -1);
  mark = KmdLogMark();
  RkgVidRtpmStopComplete(Dev);
  KCHECK(Dev->Vid.RtpmSysPending[K] == 0 && Dev->Vid.RtpmStopCall == calls0 + 1 &&
    Dev->Vid.RtpmStopSkip == skips0 && g_VidRtpmCbCount == 1 && g_VidRtpmCbComp == (LONG)K &&
    KmdLogFind(mark, "completes the F state transition left pending at stop device (power management state 2)") != NULL,
    "stop complete PmState=2 calls once: pending %ld call %ld (want %ld) skip %ld (want %ld) cb %ld comp %ld (want %lu) log %s",
    Dev->Vid.RtpmSysPending[K], Dev->Vid.RtpmStopCall, calls0 + 1L, Dev->Vid.RtpmStopSkip, skips0,
    g_VidRtpmCbCount, g_VidRtpmCbComp, K,
    KmdLogFind(mark, "completes the F state transition left pending at stop device") ? "present" : "missing");
  Dev->Vid.RtpmPmState = 3;
  InterlockedExchange(&Dev->Vid.RtpmSysPending[K], 1);
  mark = KmdLogMark();
  RkgVidRtpmStopComplete(Dev);
  KCHECK(Dev->Vid.RtpmSysPending[K] == 0 && Dev->Vid.RtpmStopCall == calls0 + 1 &&
    Dev->Vid.RtpmStopSkip == skips0 + 1 && g_VidRtpmCbCount == 1 &&
    KmdLogFind(mark, "drops the F state transition left pending at stop device: the power management state is 3 (stopped)") != NULL,
    "stop complete PmState=3 only drops: pending %ld call %ld (want %ld) skip %ld (want %ld) cb %ld (want 1) log %s",
    Dev->Vid.RtpmSysPending[K], Dev->Vid.RtpmStopCall, calls0 + 1L, Dev->Vid.RtpmStopSkip, skips0 + 1L,
    g_VidRtpmCbCount,
    KmdLogFind(mark, "drops the F state transition left pending at stop device") ? "present" : "missing");
  Dev->Vid.RtpmPmState = 0;
  Dev->DxgkDeviceHandle = savedDevHandle;
  Dev->Iface.DxgkCbCompleteFStateTransition = savedComplete;

  // 3) RkgVidRtpmStateFill：组件段按表拷贝，段 0 被 GpuRtpm 覆盖且 Refused 饱和
  Dev->Vid.RtpmPmState = 2;
  Rp->Comp[K].Cur = RKG_VID_RTPM_F1;
  Rp->Comp[K].ToF1 = 11u;
  Rp->Comp[K].ToF0 = 12u;
  Rp->Comp[K].Refused = 13u;
  Rp->Comp[K].ArrivedInF1 = 14u;
  Rp->Comp[K].Fail = 15u;
  Rp->Comp[K].LastDownUs = 16u;
  Rp->Comp[K].LastUpUs = 17u;
  Rp->Comp[K].MaxUpUs = 18u;
  RtlZeroMemory(&Dev->GpuRtpm, sizeof(Dev->GpuRtpm));
  Dev->GpuRtpm.Mode = RKG_GPU_RTPM_MODE_DRIVER;
  Dev->GpuRtpm.Cur = RKG_VID_RTPM_F0;
  Dev->GpuRtpm.ToF1 = 21u;
  Dev->GpuRtpm.ToF0 = 22u;
  Dev->GpuRtpm.Refused[0] = 0xFFFFFFF0u;
  Dev->GpuRtpm.Refused[1] = 0x00000020u;
  Dev->GpuRtpm.ArrivedInF1 = 23u;
  Dev->GpuRtpm.Fail = 24u;
  Dev->GpuRtpm.LastDownUs = 25u;
  Dev->GpuRtpm.LastUpUs = 26u;
  Dev->GpuRtpm.MaxUpUs = 27u;
  RtlZeroMemory(&Snap, sizeof(Snap));
  RkgVidRtpmStateFill(Dev, &Snap);
  KCHECK(Snap.Mode == RKG_VID_RTPM_MODE_DRIVER && Snap.Comps == Rp->Count && Snap.PmState == 2u &&
    Snap.IdleMs == RKG_VID_RTPM_IDLE_MS &&
    Snap.Seg[K].Node == Rp->Comp[K].Node && Snap.Seg[K].FState == RKG_VID_RTPM_F1 &&
    Snap.Seg[K].ToF1 == 11u && Snap.Seg[K].ToF0 == 12u && Snap.Seg[K].Refused == 13u &&
    Snap.Seg[K].ArrivedInF1 == 14u && Snap.Seg[K].Fail == 15u && Snap.Seg[K].LastDownUs == 16u &&
    Snap.Seg[K].LastUpUs == 17u && Snap.Seg[K].MaxUpUs == 18u &&
    Snap.Seg[0].Node == RKG_VID_NODE_3D && Snap.Seg[0].FState == RKG_VID_RTPM_F0 &&
    Snap.Seg[0].ToF1 == 21u && Snap.Seg[0].ToF0 == 22u && Snap.Seg[0].Refused == 0xFFFFFFFFu &&
    Snap.Seg[0].ArrivedInF1 == 23u && Snap.Seg[0].Fail == 24u && Snap.Seg[0].LastDownUs == 25u &&
    Snap.Seg[0].LastUpUs == 26u && Snap.Seg[0].MaxUpUs == 27u,
    "state fill: mode %u comps %u pm %u idle %u, seg%lu f%u %u/%u/%u/%u/%u/%u/%u/%u/%u, seg0 node %u f%u "
    "%u/%u/%u/%u/%u/%u/%u/%u/%u", Snap.Mode, Snap.Comps, Snap.PmState, Snap.IdleMs, K, Snap.Seg[K].FState,
    Snap.Seg[K].ToF1, Snap.Seg[K].ToF0, Snap.Seg[K].Refused, Snap.Seg[K].ArrivedInF1, Snap.Seg[K].Fail,
    Snap.Seg[K].LastDownUs, Snap.Seg[K].LastUpUs, Snap.Seg[K].MaxUpUs, Snap.Seg[0].Node, Snap.Seg[0].FState,
    Snap.Seg[0].ToF1, Snap.Seg[0].ToF0, Snap.Seg[0].Refused, Snap.Seg[0].ArrivedInF1, Snap.Seg[0].Fail,
    Snap.Seg[0].LastDownUs, Snap.Seg[0].LastUpUs, Snap.Seg[0].MaxUpUs);

  // 4) NodeDown 在引擎忙时拒绝：HoldNode 判忙、logRefuse 写一次、releaseNode 清掉先置上的 hold
  Rp->Comp[K].Cur = RKG_VID_RTPM_F0;
  Rp->Comp[K].Refused = 0u;
  InterlockedExchange(&E0->VidJobBusy, 1);
  InterlockedExchange(&E0->RtpmHold, 0);
  InterlockedExchange(&E1->RtpmHold, 0);
  InterlockedExchange(&E0->RtpmOff, 0);
  InterlockedExchange(&E1->RtpmOff, 0);
  busyRef0 = Dev->Vid.RtpmBusyRefused;
  mark = KmdLogMark();
  BOOLEAN downBusy = RkgVidRtpmNodeDown(Dev, K);
  KCHECK(downBusy == FALSE && Rp->Comp[K].Cur == RKG_VID_RTPM_F0 && Rp->Comp[K].Refused == 1u &&
    Dev->Vid.RtpmBusyRefused == busyRef0 + 1 && E0->RtpmHold == 0 && E1->RtpmHold == 0 &&
    E0->RtpmOff == 0 && E1->RtpmOff == 0 &&
    KmdLogFind(mark, "refused (the node is busy): queue empty 1, job in flight 1, reset pending 0, waiting for the reset 0, adapter reset 0") != NULL,
    "busy NodeDown refuses and clears partial hold: down %u cur %u refused %u busyRef %ld (want %ld) hold %ld/%ld "
    "off %ld/%ld log %s", (UINT)downBusy, Rp->Comp[K].Cur, Rp->Comp[K].Refused, Dev->Vid.RtpmBusyRefused,
    busyRef0 + 1, E0->RtpmHold, E1->RtpmHold, E0->RtpmOff, E1->RtpmOff,
    KmdLogFind(mark, "refused (the node is busy)") ? "present" : "missing");
  mark2 = KmdLogMark();
  BOOLEAN downBusy2 = RkgVidRtpmNodeDown(Dev, K);
  KCHECK(downBusy2 == FALSE && Rp->Comp[K].Refused == 2u && KmdLogFind(mark2, "refused (the node is busy)") == NULL,
    "second busy NodeDown counts without a repeated refusal line: down %u refused %u line %s",
    (UINT)downBusy2, Rp->Comp[K].Refused, KmdLogFind(mark2, "refused (the node is busy)") ? "present" : "missing");

  // 5) vidRtpmOrderUp 经系统请求的决策：忙时判定看到 job in flight，在 Decide 阶段拒绝而不进 NodeDown
  Rp->Comp[K].Cur = RKG_VID_RTPM_F0;
  ref0 = Rp->Comp[K].Refused;
  busyRef0 = Dev->Vid.RtpmBusyRefused;
  InterlockedExchange(&Dev->Vid.RtpmSysPending[K], 1);
  InterlockedExchange(&Dev->Vid.RtpmSysTarget[K], (LONG)RKG_VID_RTPM_F1);
  mark = KmdLogMark();
  RkgVidRtpmKick(Dev);
  runs = (UINT)kshim_work_run_all();
  UNREFERENCED_PARAMETER(mark);
  KCHECK(runs >= 1u && Rp->Comp[K].Refused == ref0 + 1u && Rp->Comp[K].Cur == RKG_VID_RTPM_F0 &&
    Dev->Vid.RtpmBusyRefused == busyRef0 && Dev->Vid.RtpmSysPending[K] == 0,
    "system F1 request with busy engine refused by Decide (OrderUp sees it): runs %u refused %u (want %u) cur %u "
    "busyRef %ld (want %ld) pending %ld", runs, Rp->Comp[K].Refused, ref0 + 1u, Rp->Comp[K].Cur,
    Dev->Vid.RtpmBusyRefused, busyRef0, Dev->Vid.RtpmSysPending[K]);
  mark2 = KmdLogMark();
  InterlockedExchange(&Dev->Vid.RtpmSysPending[K], 1);
  InterlockedExchange(&Dev->Vid.RtpmSysTarget[K], (LONG)RKG_VID_RTPM_F1);
  RkgVidRtpmKick(Dev);
  (VOID)kshim_work_run_all();
  KCHECK(Rp->Comp[K].Refused == ref0 + 2u && KmdLogFind(mark2, "refused (the node is busy)") == NULL,
    "second busy decision only counts: refused %u (want %u) repeat line %s", Rp->Comp[K].Refused, ref0 + 2u,
    KmdLogFind(mark2, "refused (the node is busy)") ? "present" : "missing");
  InterlockedExchange(&E0->VidJobBusy, 0);

  // 6) 空闲节点 NodeDown：置 hold 后走链，releaseNode 把两个引擎的 hold 清掉；logSwitch 写行并计数
  Rp->Comp[K].Cur = RKG_VID_RTPM_F0;
  uint32_t sw0 = (uint32_t)Dev->Vid.RtpmSwitchCount;
  mark = KmdLogMark();
  (VOID)RkgVidRtpmNodeDown(Dev, K);
  KCHECK(E0->RtpmHold == 0 && E1->RtpmHold == 0 &&
    (uint32_t)Dev->Vid.RtpmSwitchCount == sw0 + 1u && Dev->Vid.RtpmSwitching == 0 &&
    KmdLogFind(mark, "video: rtpm: component 1 (node 1 VDPU381) F0 -> F1: ") != NULL &&
    KmdLogFind(mark, "(runtime power)") != NULL,
    "idle NodeDown releases both holds and logs the switch: hold %ld/%ld switchCount %lu (was %lu) switching %ld "
    "line %s", E0->RtpmHold, E1->RtpmHold, Dev->Vid.RtpmSwitchCount, sw0, Dev->Vid.RtpmSwitching,
    KmdLogFind(mark, "video: rtpm: component 1 (node 1 VDPU381) F0 -> F1:") ? "present" : "missing");

  // 7) vidRtpmNodeQueue 经 IdleEdge：引擎忙时 IdleEdge 不布置空闲计时器，推进 100 ms 后没有 WantDown/工作项
  Rp->Comp[K].Cur = RKG_VID_RTPM_F0;
  InterlockedExchange(&E0->VidJobBusy, 1);
  RkgLockAcquire(&Dev->CtlLock);
  RkgVidRtpmIdleStart(Dev);
  RkgLockRelease(&Dev->CtlLock);
  // 先取消刚布置的计时器，再用 IdleEdge 单独观察新的布置
  RkgVidRtpmIdleCancel(Dev, RKG_VID_NODE_DECODE);
  InterlockedExchange(&Dev->Vid.RtpmWantDown[K], 0);
  pend = kshim_work_pending();
  RkgVidRtpmIdleEdge(Dev, RKG_VID_NODE_DECODE);
  kshim_clock_advance_us((ULONG64)RKG_VID_RTPM_IDLE_MS * 1000ull + 50000ull);
  (VOID)kshim_dpc_run_all();
  KCHECK(Dev->Vid.RtpmWantDown[K] == 0 && Dev->Vid.RtpmQueued == 0 && kshim_work_pending() == pend,
    "IdleEdge with busy engine (vidRtpmNodeQueue In=1) arms no idle timer: wantDown %ld queued %ld work %lu (was %llu)",
    Dev->Vid.RtpmWantDown[K], Dev->Vid.RtpmQueued, kshim_work_pending(), (unsigned long long)pend);
  InterlockedExchange(&E0->VidJobBusy, 0);

  // 8) vidRtpmTimersStop 经 Suspend：取消空闲计时器；清除停止标志后推进 100 ms 也没有 DPC 置 WantDown/排工作项
  RkgLockAcquire(&Dev->CtlLock);
  RkgVidRtpmIdleStart(Dev);
  RkgLockRelease(&Dev->CtlLock);
  RkgVidRtpmSuspend(Dev);
  InterlockedExchange(&Dev->Vid.RtpmStopping, 0);
  InterlockedExchange(&Dev->Vid.RtpmWantDown[K], 0);
  pend = kshim_work_pending();
  kshim_clock_advance_us((ULONG64)RKG_VID_RTPM_IDLE_MS * 1000ull + 50000ull);
  (VOID)kshim_dpc_run_all();
  KCHECK(Dev->Vid.RtpmWantDown[K] == 0 && Dev->Vid.RtpmQueued == 0 && kshim_work_pending() == pend,
    "Suspend cancels idle timers (vidRtpmTimersStop): wantDown %ld queued %ld work %lu (was %llu)",
    Dev->Vid.RtpmWantDown[K], Dev->Vid.RtpmQueued, kshim_work_pending(), (unsigned long long)pend);

  // 9) RkgVidRtpmIdleCancel：取消计时器并清 WantDown；推进 100 ms 没有 WantDown/工作项
  RkgLockAcquire(&Dev->CtlLock);
  RkgVidRtpmIdleStart(Dev);
  RkgLockRelease(&Dev->CtlLock);
  InterlockedExchange(&Dev->Vid.RtpmWantDown[K], 1);
  InterlockedExchange(&Dev->Vid.RtpmStopping, 0);
  RkgVidRtpmIdleCancel(Dev, RKG_VID_NODE_DECODE);
  KCHECK(Dev->Vid.RtpmWantDown[K] == 0,
    "IdleCancel clears WantDown: wantDown %ld (want 0)", Dev->Vid.RtpmWantDown[K]);
  pend = kshim_work_pending();
  kshim_clock_advance_us((ULONG64)RKG_VID_RTPM_IDLE_MS * 1000ull + 50000ull);
  (VOID)kshim_dpc_run_all();
  KCHECK(Dev->Vid.RtpmWantDown[K] == 0 && Dev->Vid.RtpmQueued == 0 && kshim_work_pending() == pend,
    "IdleCancel cancels the idle timer: wantDown %ld queued %ld work %lu (was %llu)",
    Dev->Vid.RtpmWantDown[K], Dev->Vid.RtpmQueued, kshim_work_pending(), (unsigned long long)pend);

  VidRigDown(&R);
  KmdCaseEnd();
}

int main(int argc, char **argv)
{
  if (!KmdInit(argc, argv)) return 2;
  TestF1DispatchBothCores(&k_vidFrameAssumed);
  TestF1DispatchBothCores(&k_vidFrameBoard);
  TestWorkItemsDriverObject();
  TestNodeDownUnitNotRunning();
  TestNodeDownVdec0Broken();
  TestRtpmReadersAtDispatch();
  TestWorkItemReuse();
  TestOnDemandFirstUse();
  TestOnDemandIdleDown();
  TestOnDemandStopDuringUp();
  TestOnDemandResetDuringUp();
  TestVideoStateRunningOnDemand();
  TestCoreMaskSwitchesAndNodes();
  TestPowerCycleRefusedKeepsF1();
  TestVideoUnitsReadyLogSeqLock();
  TestHwSchMixedNodesAndSubmit();
  TestHwSchOnDemandPower();
  TestEncRejectUnpoweredCountsImmediately();
  TestPowerCycleSuspendWindowSubmitWakesOnUnsuspend();
  TestVideoRtpmDefaultOnStateMachine();
  TestVideoJobPumpResetResume();
  TestVideoJobPreemptAnswer();
  TestVideoDecResultRing();
  TestVideoJobNodeMapping();
  TestReportPreemptedDirect();
  TestHwqRejectGatePaths();
  TestEscNeedsEngine();
  TestEscRefusalSlotsAndNames();
  TestEscDiagSegmentsAndFill();
  TestEscDispReadableAndVideoSecondEngine();
  TestVdecHelpersAndDpc();
  TestVdecLogsTmoClampDecErr();
  TestVdecJobElapsed();
  TestVdecRstPrepare();
  TestVdecMultiHeldAndOrderFallback();
  TestVdecMultiPreemptTakeAndHeld();
  TestVdecResetPaths();
  TestVdecVencResultPut();
  TestVdecPreemptGate();
  TestVideoRtpmHelpers();
  TestZapAfterDown();
  return KmdFinish("test_kmd_video");
}
