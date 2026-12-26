/*
 * gpu-win/mesa/tests/vdecprobe/vdecprobe_av1dec.h：AV1 的节点 2 提交路径与 -av1、-av1fault 组。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 本文件把一段 AV1 向量的每一帧串起来。节点 2 的视频上下文在这里另建一份（Unit = 2），
 * 不改 vdecprobe_kmt.h 的 CreateVideoContext（建节点 1 的上下文）：组开始时把节点 1 的上下文句柄留在一边，
 * A->hContext 换成节点 2 的句柄；组结束时换回。设备重建之后节点 2 的上下文要重建，
 * 因为 VpDeviceRebuild 只建节点 1 的上下文。
 *
 * 解码缓冲按段建：码流块、解码器级块、每作业块（CDF 输入表与输出表）、十块内部参考
 * 表面与十块后处理器输出，全部经 vdecprobe_dec.h 的 VpdBlockCreate，在建视频上下文
 * 之后映射、驻留、等分页栅栏，并用 0xE02 PT_WALK 核对第一页与护栏页，每块数据区之后
 * 一页 0xA5 护栏。布局按这一段所有帧的最大宽、高、tile 列数与最长的一帧码流算：
 * 尺寸变化时较小的帧在较大的块里解码，参考表面的宽高由库按帧记在表面表里。
 *
 * 每帧：先用 vcodec_av1_cdf_prepare 组装本作业的 CDF 输入表（primary ref 的副本或
 * 默认表），把这一帧的 tile 组载荷拷进码流块，vcodec_av1_build_ex 出写表与辅助缓冲并把
 * 码流补零到 16 字节对齐，再 VidSubmit（节点 2 的视频上下文），在视频上下文上把监视
 * 栅栏信号到下一个值并等 CPU 读到（5 秒），接着读 Escape 0xE08 的作业计数，查护栏页，
 * 五条判据都满足时 vcodec_av1_cdf_finish 把输出表取回本帧表面的副本、
 * vcodec_av1_surface_commit 写本帧表面的元数据，最后读回后处理器输出算 MD5，与向量头
 * 里的参照比。五条判据与 H.264 相同：提交返回成功、5 秒内等到栅栏、AV1 的作业计数与
 * swreg1 读数符合完成、输出与参照的 MD5 相同、护栏页不变。
 *
 * 判据的第三条用本文件的 Vpda1StateOk：AV1 的完成位是 swreg1 的 bit12、错误位是
 * bit13～18，0xE08 出参里对应 Av1Fail、Av1Timeout 与 Av1Last（ISR 读到的 swreg1
 * 原值）。vdecprobe_dec.h 的 VpdStateOk 判的是 vdec0 的 0x380 完成字（bit2 完成、
 * bit3～5、7 错误），不能原样用到 AV1，因此这里另写一份，其余判据的字段同名。
 *
 * 显示帧的 MD5 按 Y、U、V 三个平面的可见区算：8 位 NV12 每样本 1 字节，色度平面的
 * U、V 交错，按偶数、奇数字节拆开；10 位 P010 每样本 16 位小端，右移 6 位取 10 位
 * 样值后按 16 位小端再算，与 libaom 的 .md5 同口径。show_existing_frame 的帧不提交，
 * 判据是所指表面已经写出的后处理器输出的 MD5；隐藏帧提交但不比输出，其余四条照判。
 *
 * 输出比对失败时另写诊断行（只作判读，不参与判据）：码流长度与 tile 数、输出面三个
 * 分量的 MD5、整行仍是填充值的行数、本帧每个有效参考所指表面的 MD5 与输出首行字节。
 * 给了 -save 的目录时把该帧按可见尺寸写成文件（8 位 NV12、10 位 P010）。每段第一帧
 * 不论成败另写一行可见高度之下的行被写过的个数（AV1 的输出按 8 行对齐）。
 *
 * 本文件还写 -dump 的 AV1 部分：假地址从 0x20000000 起按 4 KiB 排，不建设备、不提交，
 * 打印每帧的 DXVA、tile 表、库的出参与写表；-dump -c 另把每帧的 DXVA、tile 表、CDF
 * 输入表、写表与出参写成与 -c 文件同目录的 vcodec_av1_vectors_data.h。这里不解码，
 * CDF 输出表按输入表原样填，相当于硬件没有更新 CDF。
 *
 * -av1fault 两项：av1_fault_badaddr 把后处理器输出的亮度地址换成一个映射范围内、
 * 0xE02 核实没有映射的地址，期望该帧判页错误或总线错误（swreg1 bit13：开发板上翻译
 * 不到的地址经 VSI 的 AHB 异常应答回到解码器，VSI 不报故障）、AV1 复位、进程正常；
 * av1_fault_hwtimeout 把超时阈值写 1，期望该帧判失败或超时。每项之后等 AV1 的复位完成
 * 一行、重建设备与节点 2 的上下文，再解这一段的第一帧判通过；这一帧失败时也等复位完成，
 * 下一项的提交不落在复位期间。
 *
 * -file <ivf> 解磁盘上的一份 AV01 IVF，代替内置向量：段由 vdecprobe_conffile.h 的
 * VcfBuildAv1 建（段名取文件名去掉扩展名，位深取序列头），逐显示帧按 I420 口径算 MD5
 * （8 位 NV12、10 位 P010，与向量头的参照同口径），送进逐帧与整段两个上下文并与 -md5 的
 * 清单、-md5all 的整段摘要对照，段末写一行 CONF；-md5 与 -md5all 都可缺，都缺时结论记
 * decoded。建段或库的布局拒绝落在能力之外时写一行 SKIP 与原因；第一帧被库按能力拒绝时
 * 也只写一行 SKIP、不再提交余下的帧。内置向量为空且没有 -file 时 -av1 组写一行 SKIP
 * 与原因。
 *
 * 本文件不是纯逻辑：它调用 vdecprobe.c（含原位包含的 vdecprobe_kmt.h、vdecprobe_fault.h）与 vdecprobe_dec.h 里的公用函数与常量
 * （VpdBlockCreate、VpdFenceWait、VpdJobLine、VpdGuardCheck、VpdGuardFill、
 * VpdReservation、VpDeviceRebuild、VpFindUnmapped、VpWaitStepLine、VidSubmit、
 * VideoState、StepRead、LineFind、OneLine、Info、Test、VP_CMD_BYTES 等），因此只能由
 * vdecprobe.c 在 vdecprobe_dec.h、vdecprobe_av1.h、vdecprobe_av1_vectors.h 与
 * vdecprobe_fault.h（VpFindUnmapped）之后包含；-av1、-av1fault、-file、-md5 的参数解析与分派在 vdecprobe.c
 * 里。程序不开窗口，屏幕上不绘制任何内容。
 *
 * 纯逻辑一段（文件头部不涉及寄存器库与设备的类型，与 Vpda1Walk）另由别的程序定义
 * VDECPROBE_AV1DEC_PURE 后单独包含，只取这一段做 AV1 码流的遍历；其余部分（寄存器库的头、
 * 节点 2 的上下文与提交、-av1、-av1fault 与 -dump）在这个宏下不展开。
 */

#ifndef VDECPROBE_AV1DEC_H
#define VDECPROBE_AV1DEC_H

#ifndef VDECPROBE_AV1DEC_PURE
#include "vcodec_av1.h"             /* AV1 寄存器库：布局、表面表、CDF、写表入口 */
#endif /* VDECPROBE_AV1DEC_PURE */
#include "vdecprobe_av1.h"          /* AV1 纯逻辑：IVF、OBU、帧头、DXVA 与 MD5 */
#include "vdecprobe_av1_vectors.h"  /* libaom 的八段向量与逐显示帧 MD5 */

/* 节点 2 的序与表面池：向量按 VPA_SURFACE_POOL 个号分配表面，库按纹理号取 128 项。 */
#define VPDA1_NODE_VIDEO     2u
#define VPDA1_SURFACE_POOL   VPA_SURFACE_POOL
#define VPDA1_MAX_UNITS      VPA_MD5_TEXT_MAX_ENTRIES

/* 等 AV1 复位完成一行的上限：与 H.264 的 fault_hwtimeout 等复位用的 10000 ms 一致。 */
#define VPDA1_RESET_WAIT_MS  10000u

/* -av1exp errres1（只作对照实验，与 vdecprobe_av1.h 的 VPA_AV1EXP_* 共用一个掩码，取它们不用的位）：帧间帧
   （frame_type 1）primary_ref_frame 为 7、use_ref_frame_mvs 为 1 时，库按规范 5.9.2 把错误恢复位（寄存器 5 的
   bit2，偏移 0x014）写 0；提交之前把写表里的这一位置 1，比较输出是否随之不同。内置段与 -file 都走这一处。 */
#define VPDA1_EXP_ERRRES1    0x100u
#define VPDA1_REG5_OFFSET    0x014u
#define VPDA1_REG5_ERRRES    0x4u

/* 一段向量的视图：内置向量与 -file 读进来的文件都填这一份。 */
typedef struct {
  const char     *Name;
  uint32_t        Width;
  uint32_t        Height;
  uint32_t        BitDepth;
  uint32_t        FrameCount;      /* 时间单元（IVF 帧）数 */
  uint32_t        DisplayCount;    /* 显示帧数，等于 Md5 的条数 */
  const uint8_t  *Ivf;
  size_t          IvfBytes;
  const uint32_t *UnitBytes;
  const char *const *Md5;
  /* 时间单元表（规范 5.2、5.3.1 与附录 B.2）：非空时走 Vpda1WalkUnits，按这张表逐个单元
     解析；为空（内置向量、-dump 与各后端程序）时按 Ivf 里的 IVF 帧表走。
     UnitFirst 与 UnitCount 指出这一段用到的范围：位深在序列之间变化时
     按位深切子段，每个子段用其中的一段。IndexBase 与 DisplayBase 是前面子段已经数出的
     提交帧数与输出帧数，接在后面编号。 */
  const VPA_TIME_UNIT *Units;
  uint32_t        UnitCount;
  uint32_t        UnitFirst;
  uint32_t        UnitKind;        /* VPA_UNIT_IVF、VPA_UNIT_ANNEXB、VPA_UNIT_SECTION5、VPA_UNIT_MATROSKA */
  uint32_t        IndexBase;
  uint32_t        DisplayBase;
} VPDA1_SEG;

#ifndef VDECPROBE_AV1DEC_PURE
/* 一段的解码缓冲。Layout 按这一段的最大尺寸、位深、tile 列数与最长一帧算。 */
typedef struct {
  VPD_BLOCK            Stream;                     /* 码流块：最长的一帧 tile 组加补零 */
  VPD_BLOCK            Dec;                        /* 解码器级块：五类行缓冲、全局运动、tile 信息、颗粒、MC 同步 */
  VPD_BLOCK            Job;                        /* 每作业块：CDF 输入表与输出表 */
  VPD_BLOCK            Ref[VPDA1_SURFACE_POOL];    /* 内部参考表面（4×4 分块） */
  VPD_BLOCK            Pp[VPDA1_SURFACE_POOL];     /* 后处理器输出（NV12 或 P010） */
  VCODEC_AV1_SURFACE   Surfaces[VCODEC_AV1_SURFACE_COUNT];
  uint8_t             *CdfCopy[VPDA1_SURFACE_POOL];/* 每表面 12,544 字节的 CDF 副本，按 64 对齐 */
  void                *CdfBase[VPDA1_SURFACE_POOL];/* malloc 的原指针，释放用 */
  VCODEC_AV1_LAYOUT     Layout;
  uint32_t              Width;                     /* 这一段的最大输出宽（DXVA 的 width，超分时是放大后的宽） */
  uint32_t              Height;
  uint32_t              BitDepth;                  /* 8 或 10 */
  uint32_t              Stride;                    /* 后处理器输出的行距 */
  uint32_t              HeightAligned;             /* 后处理器输出的对齐高度 */
  uint32_t              MaxTileCols;
  uint32_t              MaxStream;
  uint32_t              PpWidth[VPDA1_SURFACE_POOL];  /* 每个表面最近一次成功输出的显示宽（DXVA 的 width） */
  uint32_t              PpHeight[VPDA1_SURFACE_POOL]; /* 同上，显示高 */
  uint64_t              ResvStart;
  uint64_t              ResvSize;
  UINT64                MinAddress;
  D3DKMT_HANDLE         hFence;                    /* 节点 2 视频上下文上的监视栅栏，每帧信号到下一个值 */
  volatile UINT64      *FenceCpu;
  UINT64                FenceValue;
  const VPDA1_SEG      *Seg;
  uint32_t              LayoutCode;                /* vcodec_av1_layout 拒绝时的原因码，VCODEC_AV1_LAYOUT_OK 表示没有拒绝 */
  const char           *LayoutField;               /* 那次拒绝的字段名与取值 */
  uint32_t              LayoutValue;
} VPDA1_DEC;
#endif /* VDECPROBE_AV1DEC_PURE */

/* 一段的预解析结果：布局要用的最大值与帧数。 */
typedef struct {
  uint32_t MaxWidth;
  uint32_t MaxHeight;
  uint32_t MaxTileCols;
  uint32_t MaxStream;
  uint32_t BitDepth;
  uint32_t Frames;
  uint32_t Display;
} VPDA1_MAX;

/* 一帧的解析结果。Stream 指向这一段 IVF 缓冲里 tile 组载荷的起点，提交时拷进码流块；
   OutputAddr 非 0 时替换后处理器输出的亮度地址（故障用例）；TimeoutThreshold 为 0 时
   库写固定的周期数 0xfffffff（与主线 VDPU981 驱动相同，不按像素数分档）。 */
typedef struct {
  VPA_DXVA       Dx;
  const uint8_t *Stream;
  uint32_t       StreamBytes;
  uint32_t       Index;             /* 这一段里的解码序号 */
  uint32_t       Display;           /* 1 = 这一帧显示 */
  uint32_t       DisplayIndex;      /* 显示序号，Display 为 1 时有效 */
  uint32_t       FrameType;
  uint32_t       TileCols;
  uint32_t       BitDepth;
  uint64_t       OutputAddr;
  uint32_t       TimeoutThreshold;
  /* 时间单元表一条路（Vpda1WalkUnits）的读数：帧头所在 OBU 的层号、这一帧的 tile 组数与
     它所在的时间单元号。其余路径（内置向量、-dump）上这三项为 0。 */
  uint32_t       SpatialId;
  uint32_t       TemporalId;
  uint32_t       TileGroups;
  uint32_t       Unit;
} VPDA1_ITEM;

/* 一段的计数：Vpda1WalkEx 交回给建段与扫描，写 INFO 行与排子段用。 */
typedef struct {
  uint32_t Units;      /* 走过的时间单元数 */
  uint32_t Submitted;  /* 提交的帧数（show_existing_frame 不计） */
  uint32_t Outputs;    /* 输出帧数（每个时间单元只出最后一个显示帧） */
  uint32_t Dropped;    /* 按操作点 0 丢弃的 OBU 个数 */
  uint32_t Idc;        /* 最近一个序列头的 operating_point_idc[0] */
} VPDA1_STAT;

#ifndef VDECPROBE_AV1DEC_PURE
/* 一帧的结果：设备侧的读数与五条判据，加上库的出参。EarlyWhy 指向 EarlyText 里已经
   写好的一句说明；进库之前就放弃的帧（码流装不下、表面号越界）用它。 */
typedef struct {
  VPD_FRAME_RESULT       R;
  VCODEC_AV1_BUILD_OUT   Bo;
  const char            *EarlyWhy;
  char                   EarlyText[256];
  uint32_t               DisplayIndex;
  uint32_t               Display;
} VPDA1_RESULT;

/* 节点 2 的上下文：Node1 是组开始时节点 1 的句柄，Node2 是节点 2 的句柄。组运行期间
   A->hContext 指向 Node2，提交与栅栏信号都落在节点 2 上。 */
typedef struct {
  D3DKMT_HANDLE Node1;
  D3DKMT_HANDLE Node2;
} VPDA1_CTX;
#endif /* VDECPROBE_AV1DEC_PURE */

/* 遍历一段的回调：返回 1 = 继续，0 = 停止（不是错误）。 */
typedef int (*VPDA1_VISIT) (void *Ctx, const VPDA1_ITEM *Item, char *Why, size_t Cap);

#ifndef VDECPROBE_AV1DEC_PURE
/* ---- 节点 2 的上下文 ------------------------------------------------------------------------------------------ */

/* 建节点 2 的视频上下文（Unit = 2）。EngineAffinity 先 1，回 INVALID_PARAMETER 且还是 1
   时换 0 再试一次，与 vdecprobe_kmt.h 的 CreateVideoContext（建节点 1 的上下文）做法相同。 */
static NTSTATUS
Vpda1CtxCreate (APP *A, D3DKMT_HANDLE *hOut)
{
  D3DKMT_CREATECONTEXTVIRTUAL Cc;
  RKG_VID_CTX_PRIV            Cp;
  NTSTATUS                    Nt;
  UINT                        Aff = 1;

  *hOut = 0;
  memset (&Cp, 0, sizeof (Cp));
  Cp.Magic = RKG_VID_CTX_PRIV_MAGIC;
  Cp.Version = RKG_VID_CTX_PRIV_VERSION;
  Cp.Unit = RKG_VID_SUB_UNIT_VDPU981;
  Cp.Flags = RKG_VID_CTX_FLAGS_NONE;
  for (;;) {
    memset (&Cc, 0, sizeof (Cc));
    Cc.hDevice = A->hDevice;
    Cc.NodeOrdinal = VPDA1_NODE_VIDEO;
    Cc.EngineAffinity = Aff;
    Cc.Flags.Value = 0;
    Cc.pPrivateDriverData = &Cp;
    Cc.PrivateDriverDataSize = (UINT)sizeof (Cp);
    Cc.ClientHint = D3DKMT_CLIENTHINT_UNKNOWN;
    Nt = D3DKMTCreateContextVirtual (&Cc);
    if ((Nt == (NTSTATUS)0xC000000DL) && (Aff == 1)) {
      Aff = 0;
      continue;
    }
    break;
  }
  if ((Nt == 0) && (Cc.hContext != 0)) {
    *hOut = Cc.hContext;
  }
  return Nt;
}

/* 组开始：留下节点 1 的上下文，建节点 2 的上下文并把 A->hContext 换过去。 */
static int
Vpda1GroupBegin (APP *A, VPDA1_CTX *C)
{
  NTSTATUS Nt;

  C->Node1 = A->hContext;
  C->Node2 = 0;
  Nt = Vpda1CtxCreate (A, &C->Node2);
  if ((Nt != 0) || (C->Node2 == 0)) {
    Info ("av1: D3DKMTCreateContextVirtual on node 2 returned %s, hContext=0x%X (set Parameters\\VideoAv1=1 and restart the "
          "GPU device; the ddi: create context line in the driver log names the reason)", NtStr (Nt), (unsigned)C->Node2);
    return 0;
  }
  A->hContext = C->Node2;
  Info ("av1: node 2 context 0x%X created (unit 2); node 1 context 0x%X is kept for the end of the group",
        (unsigned)C->Node2, (unsigned)C->Node1);
  return 1;
}

/* 组结束：拆节点 2 的上下文，把节点 1 的句柄还给 main。 */
static void
Vpda1GroupEnd (APP *A, VPDA1_CTX *C)
{
  D3DKMT_DESTROYCONTEXT Dc;

  if (C->Node2 != 0) {
    memset (&Dc, 0, sizeof (Dc));
    Dc.hContext = C->Node2;
    (void)D3DKMTDestroyContext (&Dc);
    C->Node2 = 0;
  }
  A->hContext = C->Node1;
}

/* 重建设备与两个上下文：先拆节点 2 的上下文，把 A->hContext 换回节点 1，再走
   VpDeviceRebuild（它只建节点 1 的上下文与命令缓冲），最后重建节点 2 的上下文。 */
static int
Vpda1Rebuild (APP *A, VPDA1_CTX *C, const char *Tag)
{
  D3DKMT_DESTROYCONTEXT Dc;
  NTSTATUS              Nt;

  if (C->Node2 != 0) {
    memset (&Dc, 0, sizeof (Dc));
    Dc.hContext = C->Node2;
    (void)D3DKMTDestroyContext (&Dc);
    C->Node2 = 0;
  }
  A->hContext = C->Node1;
  if (VpDeviceRebuild (A, Tag) == 0) {
    return 0;
  }
  C->Node1 = A->hContext;
  Nt = Vpda1CtxCreate (A, &C->Node2);
  if ((Nt != 0) || (C->Node2 == 0)) {
    Info ("%s: the node 2 context could not be created on the new device: nt=%s", Tag, NtStr (Nt));
    return 0;
  }
  A->hContext = C->Node2;
  Info ("%s: the node 2 context 0x%X is new", Tag, (unsigned)C->Node2);
  return 1;
}
#endif /* VDECPROBE_AV1DEC_PURE */

/* ---- 遍历一段：IVF、OBU、序列头、帧头、tile 组与 DXVA ------------------------------------------------------- */

/* 时间单元里没有显示帧时的序号：一个单元里的帧按出现次序从 0 编号。 */
#define VPDA1_NO_ORDINAL 0xffffffffu

/* 一个时间单元里 OBU 的取法。附录 B 要按 frame_unit_size 与 obu_length 逐个取（规范
   B.2），IVF、低开销格式与 Matroska 的块里每个 OBU 自带 obu_size。 */
typedef struct {
  const uint8_t *Data;
  size_t         Bytes;
  size_t         Pos;        /* 下一个 OBU 的起点 */
  size_t         ObuStart;   /* 刚取到的 OBU 自己的起点：Pos 已推到它之后，写原因时用它 */
  size_t         FunitEnd;   /* 当前帧单元的末尾，附录 B 以外的封装不用 */
  int            InFunit;
  uint32_t       Kind;
} VPDA1_UNIT_ITER;

/* 取单元里的下一个 OBU。返回 1 = 取到，0 = 单元结束，-1 = 失败（原因写进 Why）。
   低开销格式与 Matroska 的块要求每个 OBU 带 obu_size（规范 5.2）。 */
static int
Vpda1UnitNext (VPDA1_UNIT_ITER *It, VPA_OBU *Obu, char *Why, size_t Cap)
{
  size_t Next = 0u;
  int    Rc;

  if (It->Kind == VPA_UNIT_ANNEXB) {
    for (;;) {
      uint64_t Size = 0u;
      size_t   At;

      if (It->Pos >= It->Bytes) {
        return 0;
      }
      if ((It->InFunit != 0) && (It->Pos >= It->FunitEnd)) {
        It->InFunit = 0;
      }
      if (It->InFunit == 0) {
        At = It->Pos;
        if (VpaLeb128Read (It->Data, It->Bytes, &It->Pos, &Size) == 0) {
          snprintf (Why, Cap, "the frame_unit_size at byte %u is not readable", (unsigned)At);
          return -1;
        }
        if ((Size == 0u) || (Size > (uint64_t)(It->Bytes - It->Pos))) {
          snprintf (Why, Cap, "the frame_unit_size %llu at byte %u does not fit the %u byte(s) left",
                    (unsigned long long)Size, (unsigned)At, (unsigned)(It->Bytes - It->Pos));
          return -1;
        }
        It->InFunit  = 1;
        It->FunitEnd = It->Pos + (size_t)Size;
        continue;
      }
      At = It->Pos;
      if (VpaLeb128Read (It->Data, It->FunitEnd, &It->Pos, &Size) == 0) {
        snprintf (Why, Cap, "the obu_length at byte %u is not readable", (unsigned)At);
        return -1;
      }
      if ((Size == 0u) || (Size > (uint64_t)(It->FunitEnd - It->Pos))) {
        snprintf (Why, Cap, "the obu_length %llu at byte %u does not fit the frame unit (%u byte(s) left)",
                  (unsigned long long)Size, (unsigned)At, (unsigned)(It->FunitEnd - It->Pos));
        return -1;
      }
      Rc = VpaObuNextLen (It->Data, It->Bytes, It->Pos, (size_t)Size, Obu, &Next);
      if (Rc != VPA_OK) {
        if ((Obu->Err.Code == VPA_ERR_OBU) && (Obu->Err.Field != NULL) &&
            (strcmp (Obu->Err.Field, "obu.obu_size") == 0)) {
          snprintf (Why, Cap, "the OBU at byte %u has obu_size %u, its obu_length at byte %u is %u",
                    (unsigned)Obu->Err.Pos, (unsigned)Obu->Err.Value, (unsigned)At, (unsigned)Size);
        } else {
          snprintf (Why, Cap, "the OBU at byte %u failed at %s (%u)", (unsigned)Obu->Err.Pos,
                    (Obu->Err.Field != NULL) ? Obu->Err.Field : "?", (unsigned)Obu->Err.Value);
        }
        return -1;
      }
      It->ObuStart = It->Pos;
      It->Pos = Next;
      return 1;
    }
  }
  if (It->Pos >= It->Bytes) {
    return 0;
  }
  /* 低开销格式（规范 5.2）要求每个 OBU 带 obu_size：先看头字节的这一位，再解其余的位。
     没有这一位时载荷到哪里结束无从得知，按这个原因拒绝，与禁止位谁先出现无关。 */
  if ((It->Kind != VPA_UNIT_IVF) && (((It->Data[It->Pos] >> 1) & 1u) == 0u)) {
    snprintf (Why, Cap, "obu_has_size_field=0 in a low-overhead stream at byte %u", (unsigned)It->Pos);
    return -1;
  }
  Rc = VpaObuNextLen (It->Data, It->Bytes, It->Pos, 0u, Obu, &Next);
  if (Rc != VPA_OK) {
    snprintf (Why, Cap, "the OBU at byte %u failed at %s (%u)", (unsigned)Obu->Err.Pos,
              (Obu->Err.Field != NULL) ? Obu->Err.Field : "?", (unsigned)Obu->Err.Value);
    return -1;
  }
  It->ObuStart = It->Pos;
  It->Pos = Next;
  return 1;
}

/* 这个时间单元里有没有序列头 OBU：有返回 1，没有或单元读不动时返回 0（读不动的原因由
   遍历在同一位置写出）。子段的起点要落在带序列头的单元上：新序列头所在单元的帧可能都被
   新操作点丢掉，第一个有帧的单元在它之后。只有一致性码流的子段切分用它，d3d12probe 经同一头文件
   取 AV1 解码而不用它，因此写 inline，免得未使用函数的告警。 */
static inline int
Vpda1UnitHasSeq (const VPA_TIME_UNIT *Unit, uint32_t Kind)
{
  VPDA1_UNIT_ITER It;
  VPA_OBU         Obu;
  char            Why[8];

  memset (&It, 0, sizeof (It));
  It.Data  = Unit->Data;
  It.Bytes = Unit->Bytes;
  It.Kind  = Kind;
  while (Vpda1UnitNext (&It, &Obu, Why, sizeof (Why)) > 0) {
    if (Obu.Type == VPA_OBU_SEQUENCE_HEADER) {
      return 1;
    }
  }
  return 0;
}

/* 规范 5.3.1 的 drop_obu()：选定的操作点里没有这一层时丢弃这个 OBU。序列头与时间分隔符
   不丢；OperatingPointIdc 为 0 表示不可伸缩，其后各 OBU 不带扩展头，也不丢。 */
static int
Vpda1ObuDropped (const VPA_SEQ_HEADER *Seq, const VPA_OBU *Obu)
{
  uint32_t Idc = Seq->OperatingPointIdc[0];

  if ((Obu->Type == VPA_OBU_SEQUENCE_HEADER) || (Obu->Type == VPA_OBU_TEMPORAL_DELIMITER)) {
    return 0;
  }
  if ((Idc == 0u) || (Obu->HasExtension == 0u)) {
    return 0;
  }
  if (((Idc >> Obu->TemporalId) & 1u) == 0u) {
    return 1;
  }
  if (((Idc >> (Obu->SpatialId + 8u)) & 1u) == 0u) {
    return 1;
  }
  return 0;
}

/* 这个帧显示与否：只读帧头最前面的几位（规范 5.9.2 的 reduced_still_picture_header、
   show_existing_frame、frame_type 与 show_frame），不完整解析，也不动参考状态。取法与
   VpaFrameHeaderParse 的前几步相同，两遍走读的结论一致。 */
static int
Vpda1FrameShown (const VPA_SEQ_HEADER *Seq, const uint8_t *Payload, size_t Bytes, int *Shown,
                 char *Why, size_t Cap)
{
  VPA_BITS R;
  uint32_t Existing;
  uint32_t Show;

  if (Seq->ReducedStillPictureHeader != 0u) {
    *Shown = 1;
    return 1;
  }
  VpaBitsInit (&R, Payload, Bytes);
  R.Field = "show_existing_frame";
  Existing = VpaBitsRead (&R, 1u);
  if (R.Err != VPA_OK) {
    snprintf (Why, Cap, "frame header failed at show_existing_frame");
    return 0;
  }
  if (Existing != 0u) {
    *Shown = 1;
    return 1;
  }
  R.Field = "frame_type";
  (void)VpaBitsRead (&R, 2u);
  R.Field = "show_frame";
  Show = VpaBitsRead (&R, 1u);
  if (R.Err != VPA_OK) {
    snprintf (Why, Cap, "frame header failed at show_frame");
    return 0;
  }
  *Shown = (Show != 0u) ? 1 : 0;
  return 1;
}

/* 按时间单元表走一段（规范 5.2 的三种封装与 Matroska 的块）。每个单元分两步：先把单元里的
   OBU 扫一遍，定下这一个单元最后一个显示帧的序号；再逐个 OBU 解析，把单元里的帧按解码次序
   列出，只给最后那个显示帧置 Display。两遍都按规范 7.5 的 SeenFrameHeader 跟踪帧何时打开、
   何时收齐：帧头打开一帧（show_existing_frame 的帧头没有 tile 组，不打开），这个帧的最后
   一组 tile（tg_end 等于 NumTiles 减 1）关上它，与打开的帧头逐字节相同的帧头只在打开期间
   是复本，收齐之后再来的同一个帧头是新的一帧。一帧的多个 tile 组合成一次提交：Stream 指
   首组载荷的起点，StreamBytes 到末组载荷的终点，tile 表的偏移相对 Stream。Stat 非空时交回
   计数。 */
static int
Vpda1WalkUnits (const VPDA1_SEG *S, VPDA1_VISIT Visit, void *Ctx, char *Why, size_t Cap,
                VPDA1_STAT *Stat)
{
  VPA_SEQ_HEADER  Seq;
  VPA_REF_STATE   Refs;
  uint32_t        Index = S->IndexBase;
  uint32_t        Display = S->DisplayBase;
  uint32_t        Dropped = 0u;
  uint32_t        Submitted = 0u;
  uint32_t        U;
  int             HaveSeq = 0;

  memset (&Seq, 0, sizeof (Seq));
  VpaRefStateInit (&Refs);
  if ((S->Units == NULL) || (S->UnitCount == 0u)) {
    snprintf (Why, Cap, "the segment has no time unit");
    return 0;
  }
  for (U = 0u; U < S->UnitCount; U++) {
    const VPA_TIME_UNIT *Unit;
    uint32_t             UnitNo = S->UnitFirst + U;
    uint32_t             LastShown = VPDA1_NO_ORDINAL;
    VPDA1_UNIT_ITER      It;
    VPA_FRAME_HEADER     Fh;
    VPA_DXVA             Dx;
    uint32_t             Ordinal = 0u;
    int                  FrameOpen = 0;
    int                  Built = 0;
    const uint8_t       *FhRaw = NULL;
    size_t               FhRawBytes = 0u;
    const uint8_t       *StreamStart = NULL;
    const uint8_t       *StreamEnd = NULL;
    uint32_t             Groups = 0u;
    uint32_t             NextTile = 0u;
    uint32_t             Spatial = 0u;
    uint32_t             Temporal = 0u;

    memset (&Fh, 0, sizeof (Fh));
    memset (&Dx, 0, sizeof (Dx));
    Unit = &S->Units[UnitNo];
    /* 第一遍：定这个单元的最后一个显示帧。序列头与按操作点丢弃的 OBU 也在这一遍算，
       但不改跨单元的状态。参考状态用一份副本，随单元里的每一帧写回（与第二遍的 VpaFrameBuild
       同一做法）：多层码流里增强层的帧按 found_ref 抄同一单元里前一层的尺寸，不跟着写回时
       会抄到旧值或空槽，tile 数随之算错。 */
    {
      VPA_SEQ_HEADER   Local;
      VPA_REF_STATE    LocalRefs;
      VPA_DXVA         LocalDx;     /* 只为写回参考状态而建，不交出去 */
      VPA_FRAME_HEADER OpenFh;      /* 打开的这一帧的帧头：取它的 tile 数 */
      int              HaveLocal = HaveSeq;
      int              Seen      = 0;   /* 规范 7.5 的 SeenFrameHeader：帧打开时为 1 */
      uint32_t         Count = 0u;
      const uint8_t   *SeenRaw = NULL;  /* 打开期间那个帧头的字节，比复本用 */
      size_t           SeenBytes = 0u;

      memcpy (&Local, &Seq, sizeof (Local));
      memcpy (&LocalRefs, &Refs, sizeof (LocalRefs));
      memset (&It, 0, sizeof (It));
      It.Data  = Unit->Data;
      It.Bytes = Unit->Bytes;
      It.Kind  = S->UnitKind;
      for (;;) {
        VPA_OBU Obu;
        int     Shown = 1;
        int     Rc = Vpda1UnitNext (&It, &Obu, Why, Cap);

        if (Rc < 0) {
          return 0;
        }
        if (Rc == 0) {
          break;
        }
        if (Obu.Type == VPA_OBU_SEQUENCE_HEADER) {
          Rc = VpaSeqHeaderFromObu (&Obu, &Local);
          if (Rc != VPA_OK) {
            snprintf (Why, Cap, "temporal unit %u: sequence header failed at %s=%u", (unsigned)UnitNo,
                      (Local.Err.Field != NULL) ? Local.Err.Field : "?", (unsigned)Local.Err.Value);
            return 0;
          }
          HaveLocal = 1;
          continue;
        }
        if (Vpda1ObuDropped (&Local, &Obu) != 0) {
          continue;
        }
        if (Obu.Skip != 0u) {
          continue;
        }
        if (Obu.Type == VPA_OBU_TILE_GROUP) {
          /* 帧打开期间，收到这一帧的最后一组 tile 就把它关上：规范 7.5 的 SeenFrameHeader
             只在这一处（tg_end 等于 NumTiles 减 1）清 0。tile 数取自帧头的 tile 信息，tg_end
             取自组头，都用第二遍的同一组解析函数读，两遍数出的帧才对得上。 */
          if (Seen != 0) {
            VPA_TILE_GROUP Tg;

            if (VpaTileGroupFromObu (&Obu, &OpenFh, &Tg) == VPA_OK) {
              if ((Tg.TgEnd + 1u) >= Tg.NumTiles) {
                Seen = 0;
              }
            }
          }
          continue;
        }
        if ((Obu.Type != VPA_OBU_FRAME) && (Obu.Type != VPA_OBU_FRAME_HEADER)) {
          continue;   /* 元数据、冗余帧头与其余类型不影响显示与否 */
        }
        if (HaveLocal == 0) {
          snprintf (Why, Cap, "temporal unit %u has no sequence header before it", (unsigned)UnitNo);
          return 0;
        }
        /* 帧头复本（规范 7.5 的 frame_header_copy()）：只在帧打开期间成立，与打开的那一份
           逐字节相同时不算一帧。帧已按 tile 组收齐之后再来的同一个帧头是新的一帧；帧打开
           期间来的不同帧头由第二遍记 error，这一遍照新的一帧算。第二遍也按这一条略过复本、
           不让它占序号，两遍的 LastShown 才对得上。 */
        if ((Obu.Type == VPA_OBU_FRAME_HEADER) && (Seen != 0) &&
            (SeenBytes == (size_t)Obu.Size) && (memcmp (SeenRaw, Obu.Payload, SeenBytes) == 0)) {
          continue;
        }
        if (Vpda1FrameShown (&Local, Obu.Payload, (size_t)Obu.Size, &Shown, Why, Cap) == 0) {
          char Text[320];

          snprintf (Text, sizeof (Text), "%s", Why);
          snprintf (Why, Cap, "temporal unit %u: %s", (unsigned)UnitNo, Text);
          return 0;
        }
        if (Shown != 0) {
          LastShown = Count;
        }
        Count++;
        /* 帧从这个帧头起打开，到它的最后一组 tile 关上；整帧 OBU 自带 tile 组，收到即关上；
           show_existing_frame 的帧头没有 tile 组，不打开帧。打开帧要读帧头的 tile 信息，帧头
           后段读不动时按 tile 数未知处理（第二遍在同一位置写出原因），这一帧因此不关门。
           每一帧（含整帧 OBU 与 show_existing_frame）都写回参考副本；解析或建帧失败时第二遍
           在同一位置写出原因，这里不写回。 */
        Seen = 0;
        memset (&OpenFh, 0, sizeof (OpenFh));
        if (VpaFrameHeaderFromObu (&Obu, &Local, &LocalRefs, &OpenFh) == VPA_OK) {
          if (OpenFh.ShowExistingFrame != 0u) {
            if (VpaShowExistingParse (Obu.Payload, (size_t)Obu.Size, &Local, &LocalRefs, &OpenFh) == VPA_OK) {
              (void)VpaFrameBuild (&Local, &OpenFh, NULL, 0u, &LocalRefs, &LocalDx);
            }
          } else {
            if (VpaFrameHeaderParseRest (Obu.Payload, (size_t)Obu.Size, &Local, &LocalRefs, &OpenFh) == VPA_OK) {
              (void)VpaFrameBuild (&Local, &OpenFh, NULL, 0u, &LocalRefs, &LocalDx);
            }
            if (Obu.Type == VPA_OBU_FRAME_HEADER) {
              Seen      = 1;
              SeenRaw   = Obu.Payload;
              SeenBytes = (size_t)Obu.Size;
            }
          }
        }
      }
    }
    /* 第二遍：逐个 OBU 解析，把这一单元的帧交出去。 */
    memset (&It, 0, sizeof (It));
    It.Data  = Unit->Data;
    It.Bytes = Unit->Bytes;
    It.Kind  = S->UnitKind;
    for (;;) {
      VPA_OBU Obu;
      int     Rc = Vpda1UnitNext (&It, &Obu, Why, Cap);

      if (Rc < 0) {
        return 0;
      }
      if (Rc == 0) {
        break;
      }
      if (Obu.Type == VPA_OBU_SEQUENCE_HEADER) {
        Rc = VpaSeqHeaderFromObu (&Obu, &Seq);
        if (Rc != VPA_OK) {
          snprintf (Why, Cap, "temporal unit %u: sequence header failed at %s=%u", (unsigned)UnitNo,
                    (Seq.Err.Field != NULL) ? Seq.Err.Field : "?", (unsigned)Seq.Err.Value);
          return 0;
        }
        HaveSeq = 1;
        continue;
      }
      if (Vpda1ObuDropped (&Seq, &Obu) != 0) {
        Dropped++;
        continue;
      }
      if (Obu.Type == VPA_OBU_TEMPORAL_DELIMITER) {
        if (FrameOpen != 0) {
          snprintf (Why, Cap, "temporal unit %u: the temporal delimiter at byte %u closes a frame whose "
                    "tile groups are missing", (unsigned)UnitNo, (unsigned)It.ObuStart);
          return 0;
        }
        continue;
      }
      if (Obu.Skip != 0u) {
        continue;
      }
      if ((Obu.Type == VPA_OBU_FRAME) || (Obu.Type == VPA_OBU_FRAME_HEADER)) {
        if (HaveSeq == 0) {
          snprintf (Why, Cap, "temporal unit %u has no sequence header before it", (unsigned)UnitNo);
          return 0;
        }
        if (FrameOpen != 0) {
          /* 帧打开期间又见帧头：与打开的帧头逐字节相同时是复本（规范 7.5 的
             frame_header_copy()），略过；不同时记 error。 */
          if ((FhRawBytes == (size_t)Obu.Size) && (memcmp (FhRaw, Obu.Payload, FhRawBytes) == 0)) {
            continue;
          }
          snprintf (Why, Cap, "temporal unit %u: a second frame header at byte %u differs from the open one",
                    (unsigned)UnitNo, (unsigned)(Obu.Payload - Unit->Data));
          return 0;
        }
        Rc = VpaFrameHeaderFromObu (&Obu, &Seq, &Refs, &Fh);
        if (Rc != VPA_OK) {
          snprintf (Why, Cap, "temporal unit %u: frame header failed at %s (%u)", (unsigned)UnitNo,
                    (Fh.Err.Field != NULL) ? Fh.Err.Field : "?", (unsigned)Fh.Err.Value);
          return 0;
        }
        Spatial  = Obu.SpatialId;
        Temporal = Obu.TemporalId;
        if (Fh.ShowExistingFrame != 0u) {
          VPDA1_ITEM Item;

          Rc = VpaShowExistingParse (Obu.Payload, (size_t)Obu.Size, &Seq, &Refs, &Fh);
          if (Rc != VPA_OK) {
            snprintf (Why, Cap, "temporal unit %u: show_existing failed at %s (%u)", (unsigned)UnitNo,
                      (Fh.Err.Field != NULL) ? Fh.Err.Field : "?", (unsigned)Fh.Err.Value);
            return 0;
          }
          Rc = VpaFrameBuild (&Seq, &Fh, NULL, 0u, &Refs, &Dx);
          if (Rc != VPA_OK) {
            snprintf (Why, Cap, "temporal unit %u: build failed at %s (%u)", (unsigned)UnitNo,
                      (Dx.Err.Field != NULL) ? Dx.Err.Field : "?", (unsigned)Dx.Err.Value);
            return 0;
          }
          memset (&Item, 0, sizeof (Item));
          Item.Dx           = Dx;
          Item.Index        = Index++;
          Item.Display      = (Ordinal == LastShown) ? 1u : 0u;
          Item.DisplayIndex = (Item.Display != 0u) ? Display++ : 0u;
          Item.FrameType    = Refs.RefFrameType[Fh.FrameToShowMapIdx];
          Item.BitDepth     = Seq.BitDepth;
          Item.SpatialId    = Spatial;
          Item.TemporalId   = Temporal;
          Item.TileGroups   = 0u;
          Item.Unit         = UnitNo;
          Ordinal++;
          if (Visit (Ctx, &Item, Why, Cap) == 0) {
            return 1;
          }
          continue;
        }
        Rc = VpaFrameHeaderParseRest (Obu.Payload, (size_t)Obu.Size, &Seq, &Refs, &Fh);
        if (Rc != VPA_OK) {
          if ((Fh.Err.Field != NULL) && (strcmp (Fh.Err.Field, "NumTiles") == 0)) {
            /* tile 的上限来自库的 tile 信息块（128 项），属能力之外。 */
            snprintf (Why, Cap, "temporal unit %u: NumTiles=%u (the library takes at most %u)",
                      (unsigned)UnitNo, (unsigned)Fh.Err.Value, (unsigned)VPA_MAX_TILES);
          } else {
            snprintf (Why, Cap, "temporal unit %u: frame header tail failed at %s (%u)", (unsigned)UnitNo,
                      (Fh.Err.Field != NULL) ? Fh.Err.Field : "?", (unsigned)Fh.Err.Value);
          }
          return 0;
        }
        FhRaw       = Obu.Payload;
        FhRawBytes  = (size_t)Obu.Size;
        FrameOpen   = 1;
        Built       = 0;
        Groups      = 0u;
        NextTile    = 0u;
        StreamStart = NULL;
        StreamEnd   = NULL;
        if (Obu.Type == VPA_OBU_FRAME) {
          /* 整帧 OBU：帧头按字节对齐之后就是一个 tile 组，组内覆盖全部 tile。 */
          VPA_TILE_GROUP Tg;
          VPDA1_ITEM     Item;
          size_t         HeaderBytes = (Fh.HeaderEndBits + 7u) / 8u;

          if (HeaderBytes > (size_t)Obu.Size) {
            snprintf (Why, Cap, "temporal unit %u: the frame header is %u byte(s), the OBU holds %u",
                      (unsigned)UnitNo, (unsigned)HeaderBytes, (unsigned)Obu.Size);
            return 0;
          }
          Rc = VpaTileGroupFromFrameObu (&Obu, &Fh, &Tg);
          if (Rc != VPA_OK) {
            snprintf (Why, Cap, "temporal unit %u: tile group failed at %s (%u)", (unsigned)UnitNo,
                      (Tg.Err.Field != NULL) ? Tg.Err.Field : "?", (unsigned)Tg.Err.Value);
            return 0;
          }
          Rc = VpaFrameBuild (&Seq, &Fh, &Tg, 0u, &Refs, &Dx);
          if (Rc != VPA_OK) {
            snprintf (Why, Cap, "temporal unit %u: build failed at %s (%u)", (unsigned)UnitNo,
                      (Dx.Err.Field != NULL) ? Dx.Err.Field : "?", (unsigned)Dx.Err.Value);
            return 0;
          }
          memset (&Item, 0, sizeof (Item));
          Item.Dx           = Dx;
          Item.Stream       = Obu.Payload + HeaderBytes;
          Item.StreamBytes  = (uint32_t)((size_t)Obu.Size - HeaderBytes);
          Item.Index        = Index++;
          Submitted++;
          Item.Display      = (Ordinal == LastShown) ? 1u : 0u;
          Item.DisplayIndex = (Item.Display != 0u) ? Display++ : 0u;
          Item.FrameType    = Fh.FrameType;
          Item.TileCols     = Fh.Tile.TileCols;
          Item.BitDepth     = Seq.BitDepth;
          Item.SpatialId    = Spatial;
          Item.TemporalId   = Temporal;
          Item.TileGroups   = 1u;
          Item.Unit         = UnitNo;
          FrameOpen         = 0;
          Ordinal++;
          if (Visit (Ctx, &Item, Why, Cap) == 0) {
            return 1;
          }
        }
        continue;
      }
      if (Obu.Type == VPA_OBU_TILE_GROUP) {
        VPA_TILE_GROUP Tg;
        uint32_t       NumTiles;

        if (FrameOpen == 0) {
          snprintf (Why, Cap, "temporal unit %u: tile group without a frame header at byte %u",
                    (unsigned)UnitNo, (unsigned)(Obu.Payload - Unit->Data));
          return 0;
        }
        Rc = VpaTileGroupFromObu (&Obu, &Fh, &Tg);
        if (Rc != VPA_OK) {
          snprintf (Why, Cap, "temporal unit %u: tile group %u failed at %s (%u)", (unsigned)UnitNo,
                    (unsigned)Groups, (Tg.Err.Field != NULL) ? Tg.Err.Field : "?", (unsigned)Tg.Err.Value);
          return 0;
        }
        NumTiles = Tg.NumTiles;
        if (Tg.TgStart != NextTile) {
          /* 第一组没有上一组，`NextTile` 的初值 0 不表示某个 `tg_end`：这一支单独写一句。 */
          if (Groups == 0u) {
            snprintf (Why, Cap, "temporal unit %u: tg_start %u of the first tile group is not 0",
                      (unsigned)UnitNo, (unsigned)Tg.TgStart);
          } else {
            snprintf (Why, Cap, "temporal unit %u: tg_start %u does not follow tg_end %u",
                      (unsigned)UnitNo, (unsigned)Tg.TgStart, (unsigned)(NextTile - 1u));
          }
          return 0;
        }
        if (Built == 0) {
          Rc = VpaFrameBuild (&Seq, &Fh, NULL, 0u, &Refs, &Dx);
          if (Rc != VPA_OK) {
            snprintf (Why, Cap, "temporal unit %u: build failed at %s (%u)", (unsigned)UnitNo,
                      (Dx.Err.Field != NULL) ? Dx.Err.Field : "?", (unsigned)Dx.Err.Value);
            return 0;
          }
          Built       = 1;
          StreamStart = Obu.Payload;
        }
        Rc = VpaFillTiles (&Tg, (size_t)(Obu.Payload - StreamStart), Dx.Tile, VPA_MAX_TILES,
                           &Dx.TileCount, &Dx.Err);
        if (Rc != VPA_OK) {
          snprintf (Why, Cap, "temporal unit %u: tiles failed at %s (%u)", (unsigned)UnitNo,
                    (Dx.Err.Field != NULL) ? Dx.Err.Field : "?", (unsigned)Dx.Err.Value);
          return 0;
        }
        StreamEnd = Obu.Payload + Obu.Size;
        Groups++;
        NextTile = Tg.TgEnd + 1u;
        if (NextTile >= NumTiles) {
          VPDA1_ITEM Item;

          memset (&Item, 0, sizeof (Item));
          Item.Dx           = Dx;
          Item.Stream       = StreamStart;
          Item.StreamBytes  = (uint32_t)(size_t)(StreamEnd - StreamStart);
          Item.Index        = Index++;
          Submitted++;
          Item.Display      = (Ordinal == LastShown) ? 1u : 0u;
          Item.DisplayIndex = (Item.Display != 0u) ? Display++ : 0u;
          Item.FrameType    = Fh.FrameType;
          Item.TileCols     = Fh.Tile.TileCols;
          Item.BitDepth     = Seq.BitDepth;
          Item.SpatialId    = Spatial;
          Item.TemporalId   = Temporal;
          Item.TileGroups   = Groups;
          Item.Unit         = UnitNo;
          FrameOpen         = 0;
          Built             = 0;
          Ordinal++;
          if (Visit (Ctx, &Item, Why, Cap) == 0) {
            return 1;
          }
        }
        continue;
      }
      /* 元数据（5）、冗余帧头（7）与其余类型：略过。 */
    }
    if (FrameOpen != 0) {
      snprintf (Why, Cap, "temporal unit %u has a frame header without a tile group", (unsigned)UnitNo);
      return 0;
    }
  }
  if (Stat != NULL) {
    Stat->Units     = S->UnitCount;
    Stat->Submitted = Submitted;
    Stat->Outputs   = Display - S->DisplayBase;
    Stat->Dropped   = Dropped;
    Stat->Idc       = Seq.OperatingPointIdc[0];
  }
  return 1;
}

static int Vpda1WalkIvf (const VPDA1_SEG *S, VPDA1_VISIT Visit, void *Ctx, char *Why, size_t Cap);

/* 解析一段并逐帧回调。失败时 Why 写原因（解析位置与字段）。段给了时间单元表时按那一张表
   走（Vpda1WalkUnits），否则按 IVF 的帧表走（内置向量与各后端程序）。写成 static inline：
   只测建段、不用遍历的编译单元（vdecprobe_test）里本函数没有被引用，不因此报未使用函数。 */
static inline int
Vpda1Walk (const VPDA1_SEG *S, VPDA1_VISIT Visit, void *Ctx, char *Why, size_t Cap)
{
  if (S->Units != NULL) {
    return Vpda1WalkUnits (S, Visit, Ctx, Why, Cap, NULL);
  }
  return Vpda1WalkIvf (S, Visit, Ctx, Why, Cap);
}

/* 同 Vpda1Walk，另交回计数（建段与扫描写 INFO 行、排子段用）。写成 static inline：只用
   Vpda1Walk 的编译单元（各后端程序）里本函数没有被引用，不因此报未使用函数。 */
static inline int
Vpda1WalkEx (const VPDA1_SEG *S, VPDA1_VISIT Visit, void *Ctx, char *Why, size_t Cap,
             VPDA1_STAT *Stat)
{
  memset (Stat, 0, sizeof (*Stat));
  if (S->Units == NULL) {
    if (Vpda1WalkIvf (S, Visit, Ctx, Why, Cap) == 0) {
      return 0;
    }
    Stat->Units = S->FrameCount;
    return 1;
  }
  return Vpda1WalkUnits (S, Visit, Ctx, Why, Cap, Stat);
}

/* IVF 帧表的一条路：按 IVF 帧表逐个时间单元走，一个 tile 组交出一次。内置向量、-dump 与
   各后端程序走这一条。 */
static int
Vpda1WalkIvf (const VPDA1_SEG *S, VPDA1_VISIT Visit, void *Ctx, char *Why, size_t Cap)
{

  VPA_IVF         Head;
  VPA_IVF_FRAME   Frames[VPDA1_MAX_UNITS];
  VPA_SEQ_HEADER  Seq;
  VPA_REF_STATE   Refs;
  uint32_t        Count = 0u;
  uint32_t        Unit;
  uint32_t        Index = 0u;
  uint32_t        Display = 0u;
  int             HaveSeq = 0;
  int             Rc;

  memset (&Head, 0, sizeof (Head));
  memset (Frames, 0, sizeof (Frames));
  memset (&Seq, 0, sizeof (Seq));
  VpaRefStateInit (&Refs);
  Rc = VpaIvfParseFrames (S->Ivf, S->IvfBytes, &Head, Frames, VPDA1_MAX_UNITS, &Count);
  if (Rc != VPA_OK) {
    snprintf (Why, Cap, "IVF parse failed at %s (%u)", (Head.Err.Field != NULL) ? Head.Err.Field : "?",
              (unsigned)Head.Err.Value);
    return 0;
  }
  if (Count == 0u) {
    snprintf (Why, Cap, "the IVF file has no frame");
    return 0;
  }
  if (Count != S->FrameCount) {
    snprintf (Why, Cap, "the IVF file has %u frame(s), the vector header says %u", (unsigned)Count,
              (unsigned)S->FrameCount);
    return 0;
  }

  for (Unit = 0u; Unit < Count; Unit++) {
    size_t Pos = 0u;
    size_t Next = 0u;
    int    Pending = 0;
    VPA_FRAME_HEADER Fh;

    memset (&Fh, 0, sizeof (Fh));
    while (Pos < Frames[Unit].Bytes) {
      VPA_OBU Obu;

      Rc = VpaObuNext (Frames[Unit].Data, Frames[Unit].Bytes, Pos, &Obu, &Next);
      if (Rc != VPA_OK) {
        snprintf (Why, Cap, "unit %u: OBU parse failed at %s (%u)", (unsigned)Unit,
                  (Obu.Err.Field != NULL) ? Obu.Err.Field : "?", (unsigned)Obu.Err.Value);
        return 0;
      }
      if (Obu.Skip != 0u) {
        Pos = Next;
        continue;
      }
      if (Obu.Type == VPA_OBU_SEQUENCE_HEADER) {
        Rc = VpaSeqHeaderFromObu (&Obu, &Seq);
        if (Rc != VPA_OK) {
          snprintf (Why, Cap, "sequence header failed at %s (%u)",
                    (Seq.Err.Field != NULL) ? Seq.Err.Field : "?", (unsigned)Seq.Err.Value);
          return 0;
        }
        HaveSeq = 1;
      } else if ((Obu.Type == VPA_OBU_FRAME) || (Obu.Type == VPA_OBU_FRAME_HEADER)) {
        VPA_DXVA Dx;
        VPDA1_ITEM Item;

        if (HaveSeq == 0) {
          snprintf (Why, Cap, "unit %u has no sequence header before it", (unsigned)Unit);
          return 0;
        }
        Rc = VpaFrameHeaderFromObu (&Obu, &Seq, &Refs, &Fh);
        if (Rc != VPA_OK) {
          snprintf (Why, Cap, "unit %u: frame header failed at %s (%u)", (unsigned)Unit,
                    (Fh.Err.Field != NULL) ? Fh.Err.Field : "?", (unsigned)Fh.Err.Value);
          return 0;
        }
        if (Fh.ShowExistingFrame != 0u) {
          Rc = VpaShowExistingParse (Obu.Payload, (size_t)Obu.Size, &Seq, &Refs, &Fh);
          if (Rc != VPA_OK) {
            snprintf (Why, Cap, "unit %u: show_existing failed at %s (%u)", (unsigned)Unit,
                      (Fh.Err.Field != NULL) ? Fh.Err.Field : "?", (unsigned)Fh.Err.Value);
            return 0;
          }
          Rc = VpaFrameBuild (&Seq, &Fh, NULL, 0u, &Refs, &Dx);
          if (Rc != VPA_OK) {
            snprintf (Why, Cap, "unit %u: build failed at %s (%u)", (unsigned)Unit,
                      (Dx.Err.Field != NULL) ? Dx.Err.Field : "?", (unsigned)Dx.Err.Value);
            return 0;
          }
          memset (&Item, 0, sizeof (Item));
          Item.Dx = Dx;
          Item.Index = Index++;
          Item.Display = 1u;
          Item.DisplayIndex = Display++;
          Item.FrameType = Refs.RefFrameType[Fh.FrameToShowMapIdx];
          Item.BitDepth = Seq.BitDepth;
          if (Visit (Ctx, &Item, Why, Cap) == 0) {
            return 1;
          }
        } else {
          Rc = VpaFrameHeaderParseRest (Obu.Payload, (size_t)Obu.Size, &Seq, &Refs, &Fh);
          if (Rc != VPA_OK) {
            snprintf (Why, Cap, "unit %u: frame header tail failed at %s (%u)", (unsigned)Unit,
                      (Fh.Err.Field != NULL) ? Fh.Err.Field : "?", (unsigned)Fh.Err.Value);
            return 0;
          }
          if (Obu.Type == VPA_OBU_FRAME) {
            size_t HeaderBytes = (Fh.HeaderEndBits + 7u) / 8u;
            VPA_TILE_GROUP Tg;

            if (HeaderBytes > (size_t)Obu.Size) {
              snprintf (Why, Cap, "unit %u: the frame header is %u byte(s), the OBU holds %u", (unsigned)Unit,
                        (unsigned)HeaderBytes, (unsigned)Obu.Size);
              return 0;
            }
            Rc = VpaTileGroupFromFrameObu (&Obu, &Fh, &Tg);
            if (Rc != VPA_OK) {
              snprintf (Why, Cap, "unit %u: tile group failed at %s (%u)", (unsigned)Unit,
                        (Tg.Err.Field != NULL) ? Tg.Err.Field : "?", (unsigned)Tg.Err.Value);
              return 0;
            }
            Rc = VpaFrameBuild (&Seq, &Fh, &Tg, 0u, &Refs, &Dx);
            if (Rc != VPA_OK) {
              snprintf (Why, Cap, "unit %u: build failed at %s (%u)", (unsigned)Unit,
                        (Dx.Err.Field != NULL) ? Dx.Err.Field : "?", (unsigned)Dx.Err.Value);
              return 0;
            }
            memset (&Item, 0, sizeof (Item));
            Item.Dx = Dx;
            Item.Stream = Obu.Payload + HeaderBytes;
            Item.StreamBytes = (uint32_t)((size_t)Obu.Size - HeaderBytes);
            Item.Index = Index++;
            Item.Display = (Fh.ShowFrame != 0u) ? 1u : 0u;
            Item.DisplayIndex = (Item.Display != 0u) ? Display++ : 0u;
            Item.FrameType = Fh.FrameType;
            Item.TileCols = Fh.Tile.TileCols;
            Item.BitDepth = Seq.BitDepth;
            if (Visit (Ctx, &Item, Why, Cap) == 0) {
              return 1;
            }
          } else {
            Pending = 1;
            Pos = Next;
            continue;
          }
        }
      } else if (Obu.Type == VPA_OBU_TILE_GROUP) {
        VPA_DXVA Dx;
        VPDA1_ITEM Item;
        VPA_TILE_GROUP Tg;

        if (Pending == 0) {
          snprintf (Why, Cap, "unit %u: tile group without a frame header", (unsigned)Unit);
          return 0;
        }
        Rc = VpaTileGroupFromObu (&Obu, &Fh, &Tg);
        if (Rc != VPA_OK) {
          snprintf (Why, Cap, "unit %u: tile group failed at %s (%u)", (unsigned)Unit,
                    (Tg.Err.Field != NULL) ? Tg.Err.Field : "?", (unsigned)Tg.Err.Value);
          return 0;
        }
        Rc = VpaFrameBuild (&Seq, &Fh, &Tg, 0u, &Refs, &Dx);
        if (Rc != VPA_OK) {
          snprintf (Why, Cap, "unit %u: build failed at %s (%u)", (unsigned)Unit,
                    (Dx.Err.Field != NULL) ? Dx.Err.Field : "?", (unsigned)Dx.Err.Value);
          return 0;
        }
        memset (&Item, 0, sizeof (Item));
        Item.Dx = Dx;
        Item.Stream = Obu.Payload;
        Item.StreamBytes = Obu.Size;
        Item.Index = Index++;
        Item.Display = (Fh.ShowFrame != 0u) ? 1u : 0u;
        Item.DisplayIndex = (Item.Display != 0u) ? Display++ : 0u;
        Item.FrameType = Fh.FrameType;
        Item.TileCols = Fh.Tile.TileCols;
        Item.BitDepth = Seq.BitDepth;
        Pending = 0;
        if (Visit (Ctx, &Item, Why, Cap) == 0) {
          return 1;
        }
      }
      Pos = Next;
    }
    if (Pending != 0) {
      snprintf (Why, Cap, "unit %u has a frame header without a tile group", (unsigned)Unit);
      return 0;
    }
  }
  return 1;
}

/* ---- 表面的 I420 摘要（纯逻辑） ------------------------------------------------------------------------------- */

/* 一个平面按可见区更新 MD5。Step 是相邻样本的字节数（8 位色度 2、10 位色度 4），Offset
   是 U 或 V 的起点；10 位取 16 位小端、右移 6 位成 10 位样值再按 16 位小端算。这一份不碰
   寄存器库与设备（位深按 10 判），单测据此核对摘要口径。 */
static inline void
Vpda1Md5Plane (VPA_MD5 *M, const uint8_t *Base, uint32_t Stride, uint32_t Rows, uint32_t Samples,
               uint32_t BitDepth, uint32_t Step, uint32_t Offset)
{
  uint32_t Row;
  uint32_t S;

  for (Row = 0u; Row < Rows; Row++) {
    const uint8_t *P = Base + (size_t)Row * Stride + Offset;

    if (BitDepth == 10u) {
      for (S = 0u; S < Samples; S++) {
        const uint8_t *Q = P + (size_t)S * Step;
        uint16_t       V = (uint16_t)((((uint32_t)Q[0] | ((uint32_t)Q[1] << 8)) >> 6) & 0x3FFu);
        uint8_t        B[2];

        B[0] = (uint8_t)(V & 0xFFu);
        B[1] = (uint8_t)(V >> 8);
        VpaMd5Update (M, B, 2u);
      }
    } else {
      for (S = 0u; S < Samples; S++) {
        VpaMd5Update (M, P + (size_t)S * Step, 1u);
      }
    }
  }
}

/* 一个后处理器输出表面的 MD5（Vpda1OutputMd5 的正文）：亮度可见区，再色度可见区的 U、V
   两个分量。Base 是表面起点，ChromaOffset 是色度平面相对它的偏移，Stride 是两个平面共用
   的行距；Width、Height 是这一帧的显示宽高，BitDepth 取 8 或 10。 */
static inline void
Vpda1SurfaceMd5 (const uint8_t *Base, uint32_t Stride, size_t ChromaOffset, uint32_t Width,
                 uint32_t Height, uint32_t BitDepth, char Hex[VPA_MD5_HEX_BYTES])
{
  const uint8_t *Chroma = Base + ChromaOffset;
  VPA_MD5        M;
  uint8_t        Digest[VPA_MD5_DIGEST_BYTES];
  uint32_t       Ten = (BitDepth == 10u) ? 1u : 0u;

  VpaMd5Init (&M);
  Vpda1Md5Plane (&M, Base, Stride, Height, Width, BitDepth, Ten ? 2u : 1u, 0u);
  Vpda1Md5Plane (&M, Chroma, Stride, (Height + 1u) / 2u, (Width + 1u) / 2u, BitDepth, Ten ? 4u : 2u, 0u);
  Vpda1Md5Plane (&M, Chroma, Stride, (Height + 1u) / 2u, (Width + 1u) / 2u, BitDepth, Ten ? 4u : 2u,
                 Ten ? 2u : 1u);
  VpaMd5Final (&M, Digest);
  VpaMd5Hex (Digest, Hex);
}

#ifndef VDECPROBE_AV1DEC_PURE
/* 预解析：取最大宽、高、tile 列数、最长一帧码流、位深与帧数。 */
static int
Vpda1MaxVisit (void *Ctx, const VPDA1_ITEM *Item, char *Why, size_t Cap)
{
  VPDA1_MAX *M = (VPDA1_MAX *)Ctx;

  if (Item->BitDepth != 0u) {
    if (M->BitDepth == 0u) {
      M->BitDepth = Item->BitDepth;
    } else if (M->BitDepth != Item->BitDepth) {
      snprintf (Why, Cap, "the segment mixes %u-bit and %u-bit frames", (unsigned)M->BitDepth,
                (unsigned)Item->BitDepth);
      return 0;
    }
  }
  if (Item->Dx.Submit != 0u) {
    if (Item->Dx.Pic.width > M->MaxWidth) {
      M->MaxWidth = Item->Dx.Pic.width;
    }
    if (Item->Dx.Pic.height > M->MaxHeight) {
      M->MaxHeight = Item->Dx.Pic.height;
    }
    if (Item->Dx.Pic.tiles.cols > M->MaxTileCols) {
      M->MaxTileCols = Item->Dx.Pic.tiles.cols;
    }
    if (Item->StreamBytes > M->MaxStream) {
      M->MaxStream = Item->StreamBytes;
    }
    M->Frames++;
  }
  if (Item->Display != 0u) {
    M->Display++;
  }
  return 1;
}

static int
Vpda1MaxPass (const VPDA1_SEG *S, VPDA1_MAX *M, char *Why, size_t Cap)
{
  memset (M, 0, sizeof (*M));
  if (Vpda1Walk (S, Vpda1MaxVisit, M, Why, Cap) == 0) {
    return 0;
  }
  if ((M->Frames == 0u) || (M->MaxWidth == 0u) || (M->MaxHeight == 0u) ||
      (M->MaxTileCols == 0u) || (M->MaxStream == 0u)) {
    snprintf (Why, Cap, "the segment has %u submitted frame(s), %ux%u, %u tile column(s), %u stream byte(s)",
              (unsigned)M->Frames, (unsigned)M->MaxWidth, (unsigned)M->MaxHeight,
              (unsigned)M->MaxTileCols, (unsigned)M->MaxStream);
    return 0;
  }
  if (M->Display != S->DisplayCount) {
    snprintf (Why, Cap, "the segment has %u display frame(s), the vector header has %u MD5 line(s)",
              (unsigned)M->Display, (unsigned)S->DisplayCount);
    return 0;
  }
  if (M->BitDepth != S->BitDepth) {
    snprintf (Why, Cap, "the frames are %u-bit, the vector header says %u-bit", (unsigned)M->BitDepth,
              (unsigned)S->BitDepth);
    return 0;
  }
  return 1;
}

/* 取这一段的第一帧提交项（故障用例在重建之后重解它）。 */
typedef struct {
  VPDA1_ITEM Item;
  int        Have;
} VPDA1_FIRST;

static int
Vpda1FirstVisit (void *Ctx, const VPDA1_ITEM *Item, char *Why, size_t Cap)
{
  VPDA1_FIRST *F = (VPDA1_FIRST *)Ctx;

  (void)Why;
  (void)Cap;
  if (Item->Dx.Submit != 0u) {
    F->Item = *Item;
    F->Have = 1;
    return 0;
  }
  return 1;
}

static int
Vpda1FirstFrame (const VPDA1_SEG *S, VPDA1_FIRST *F, char *Why, size_t Cap)
{
  memset (F, 0, sizeof (*F));
  if (Vpda1Walk (S, Vpda1FirstVisit, F, Why, Cap) == 0) {
    return 0;
  }
  if (F->Have == 0) {
    snprintf (Why, Cap, "the segment has no submitted frame");
    return 0;
  }
  return 1;
}

/* ---- 解码缓冲 -------------------------------------------------------------------------------------------------- */

static void
Vpda1DecDestroy (APP *A, VPDA1_DEC *D)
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
  for (I = 0u; I < VPDA1_SURFACE_POOL; I++) {
    VpdBlockDestroy (A, &D->Pp[I]);
    VpdBlockDestroy (A, &D->Ref[I]);
    free (D->CdfBase[I]);
    D->CdfBase[I] = NULL;
    D->CdfCopy[I] = NULL;
  }
  VpdBlockDestroy (A, &D->Job);
  VpdBlockDestroy (A, &D->Dec);
  VpdBlockDestroy (A, &D->Stream);
}

/* 建一段的解码缓冲：算布局 → 读预留区 → 码流、解码器级块、每作业块、十块参考表面与
   十块后处理器输出各经 VpdBlockCreate → 建监视栅栏 → 分配十份 CDF 副本 → 填表面表。
   任何一步失败把已建的分配拆掉并返回 0。 */
static int
Vpda1DecInit (APP *A, VPDA1_DEC *D, const VPDA1_SEG *S, const VPDA1_MAX *M, char *Why, size_t Cap)
{
  VCODEC_LAYOUT_ERROR              Le;
  D3DKMT_CREATESYNCHRONIZATIONOBJECT2 Cf;
  uint32_t                         Format;
  uint32_t                         I;
  NTSTATUS                         Nt;

  memset (D, 0, sizeof (*D));
  D->Seg = S;
  D->Width = M->MaxWidth;
  D->Height = M->MaxHeight;
  D->BitDepth = M->BitDepth;
  D->MaxTileCols = M->MaxTileCols;
  D->MaxStream = M->MaxStream;
  D->Stride = (M->BitDepth == VCODEC_AV1_BIT_DEPTH_10)
                  ? (((M->MaxWidth * 2u) + 15u) & ~15u)
                  : ((M->MaxWidth + 15u) & ~15u);
  D->HeightAligned = (M->MaxHeight + 7u) & ~7u;
  Format = (M->BitDepth == VCODEC_AV1_BIT_DEPTH_10) ? VCODEC_AV1_PP_FORMAT_P010
                                                    : VCODEC_AV1_PP_FORMAT_NV12;
  if (vcodec_av1_layout (D->Width, D->Height, D->BitDepth, D->MaxTileCols, Format, D->Stride,
                         D->HeightAligned, D->MaxStream, &D->Layout, &Le) != VCODEC_AV1_LAYOUT_OK) {
    D->LayoutCode = Le.Code;
    D->LayoutField = Le.Field;
    D->LayoutValue = Le.Value;
    snprintf (Why, Cap, "the library refused the buffer layout: %s = %u (%s)",
              (Le.Field != NULL) ? Le.Field : "?", Le.Value, vcodec_av1_layout_reason_name (Le.Code));
    return 0;
  }
  D->LayoutCode = VCODEC_AV1_LAYOUT_OK;

  if (VpdReservation (A, &D->ResvStart, &D->ResvSize) == 0) {
    snprintf (Why, Cap, "the reservation could not be read with 0xE02 PT_WALK");
    return 0;
  }
  D->MinAddress = (D->ResvSize != 0u) ? (D->ResvStart + D->ResvSize) : VPD_LOW_ADDRESS;
  if (D->MinAddress < VPD_LOW_ADDRESS) {
    D->MinAddress = VPD_LOW_ADDRESS;
  }
  Info ("av1: %s: reservation [0x%llX,+0x%llX); allocations map in [0x%llX, 0x%llX) after the video context; "
        "%ux%u bit depth %u tile columns %u; stride %u aligned height %u; stream %u byte(s)", S->Name,
        (unsigned long long)D->ResvStart, (unsigned long long)D->ResvSize,
        (unsigned long long)D->MinAddress, (unsigned long long)VPD_TOP_ADDRESS, D->Width, D->Height,
        D->BitDepth, D->MaxTileCols, D->Stride, D->HeightAligned, D->MaxStream);

  if (VpdBlockCreate (A, D->Layout.StreamSize, D->MinAddress, VPD_LABEL_STREAM, &D->Stream, "av1 stream") == 0) {
    goto Fail;
  }
  if (VpdBlockCreate (A, D->Layout.Dec.Size, D->MinAddress, VPD_LABEL_PRIV, &D->Dec, "av1 decoder block") == 0) {
    goto Fail;
  }
  if (VpdBlockCreate (A, D->Layout.Job.Size, D->MinAddress, VPD_LABEL_RCB, &D->Job, "av1 job block") == 0) {
    goto Fail;
  }
  for (I = 0u; I < VPDA1_SURFACE_POOL; I++) {
    if (VpdBlockCreate (A, D->Layout.Ref.Size, D->MinAddress, VPD_LABEL_SURFACE, &D->Ref[I],
                        "av1 reference surface") == 0) {
      goto Fail;
    }
    if (VpdBlockCreate (A, D->Layout.Pp.Size, D->MinAddress, VPD_LABEL_SURFACE, &D->Pp[I],
                        "av1 output surface") == 0) {
      goto Fail;
    }
  }

  memset (&Cf, 0, sizeof (Cf));
  Cf.hDevice = A->hDevice;
  Cf.Info.Type = D3DDDI_MONITORED_FENCE;
  Cf.Info.Flags.Value = 0u;
  Cf.Info.MonitoredFence.InitialFenceValue = 0u;
  Cf.Info.MonitoredFence.EngineAffinity = 0u;
  Nt = D3DKMTCreateSynchronizationObject2 (&Cf);
  if ((Nt != 0) || (Cf.hSyncObject == 0) || (Cf.Info.MonitoredFence.FenceValueCPUVirtualAddress == NULL)) {
    snprintf (Why, Cap, "D3DKMTCreateSynchronizationObject2(monitored fence) failed: nt=%s hSyncObject=0x%X cpu=%p",
              NtStr (Nt), (unsigned)Cf.hSyncObject, (void *)Cf.Info.MonitoredFence.FenceValueCPUVirtualAddress);
    goto Fail;
  }
  D->hFence = Cf.hSyncObject;
  D->FenceCpu = (volatile UINT64 *)Cf.Info.MonitoredFence.FenceValueCPUVirtualAddress;

  for (I = 0u; I < VPDA1_SURFACE_POOL; I++) {
    D->CdfBase[I] = malloc ((size_t)VCODEC_AV1_CDF_COPY_SIZE + 63u);
    if (D->CdfBase[I] == NULL) {
      snprintf (Why, Cap, "malloc(%u) failed for CDF copy %u", (unsigned)VCODEC_AV1_CDF_COPY_SIZE, (unsigned)I);
      goto Fail;
    }
    D->CdfCopy[I] = (uint8_t *)(((uintptr_t)D->CdfBase[I] + 63u) & ~(uintptr_t)63u);
    memset (D->CdfCopy[I], 0, VCODEC_AV1_CDF_COPY_SIZE);
    D->Surfaces[I].LumaAddr = D->Ref[I].Gpu;
    D->Surfaces[I].ChromaAddr = D->Ref[I].Gpu + D->Layout.Ref.ChromaOffset;
    D->Surfaces[I].MvAddr = D->Ref[I].Gpu + D->Layout.Ref.MvOffset;
    D->Surfaces[I].Cdf = D->CdfCopy[I];
    D->Surfaces[I].Valid = 0u;
  }

  Info ("av1: %s: stream va=0x%llX size=%llu; decoder block va=0x%llX size=%llu; job block va=0x%llX size=%llu "
        "(CDF in at %u, out at %u); surface pool %u", S->Name,
        (unsigned long long)D->Stream.Gpu, (unsigned long long)D->Stream.Bytes,
        (unsigned long long)D->Dec.Gpu, (unsigned long long)D->Dec.Bytes,
        (unsigned long long)D->Job.Gpu, (unsigned long long)D->Job.Bytes,
        (unsigned)D->Layout.Job.CdfIn.Offset, (unsigned)D->Layout.Job.CdfOut.Offset,
        (unsigned)VPDA1_SURFACE_POOL);
  for (I = 0u; I < VPDA1_SURFACE_POOL; I++) {
    Info ("av1: %s: surface[%u] luma va=0x%llX chroma va=0x%llX mv va=0x%llX; output va=0x%llX size=%llu",
          S->Name, I, (unsigned long long)D->Surfaces[I].LumaAddr,
          (unsigned long long)D->Surfaces[I].ChromaAddr, (unsigned long long)D->Surfaces[I].MvAddr,
          (unsigned long long)D->Pp[I].Gpu, (unsigned long long)D->Pp[I].Bytes);
  }
  Info ("av1: %s: every block is resident (D3DKMTMakeResident) and its first and guard page are mapped in the GPU page "
        "table (0xE02 PT_WALK)", S->Name);
  return 1;

Fail:
  Vpda1DecDestroy (A, D);
  return 0;
}

/* ---- 一帧 ------------------------------------------------------------------------------------------------------ */

/* CDF 源：primary_ref_frame 为 7 或 primary ref 的表面无效时为空（用默认表），否则是
   那一帧表面的 CDF 副本。primary ref 的槽号在 frame_refs[i].Index，纹理号在
   RefFrameMapTextureIndex[槽]。 */
static inline const uint8_t *
Vpda1CdfSource (const DXVA_PicParams_AV1 *Pp, const VCODEC_AV1_SURFACE *Surfaces)
{
  uint32_t Slot;
  uint32_t Tex;

  if (Pp->primary_ref_frame == VCODEC_AV1_PRIMARY_REF_NONE) {
    return NULL;
  }
  if (Pp->primary_ref_frame >= VCODEC_AV1_REFS_PER_FRAME) {
    return NULL;
  }
  Slot = (uint32_t)Pp->frame_refs[Pp->primary_ref_frame].Index;
  if (Slot >= VCODEC_AV1_NUM_REF_FRAMES) {
    return NULL;
  }
  Tex = (uint32_t)Pp->RefFrameMapTextureIndex[Slot];
  if (Tex >= VPDA1_SURFACE_POOL) {
    return NULL;
  }
  if (Surfaces[Tex].Valid == 0u) {
    return NULL;
  }
  return Surfaces[Tex].Cdf;
}

/* 判据的第三条：0xE08 两次都读到了，AV1 的失败与超时计数没有增加，且 ISR 最近一次读到
   的 swreg1 有 bit12（完成）、没有 bit13～18（总线、缓冲空、ASO、码流、slice、超时）。 */
static inline int
Vpda1StateOk (const VPD_FRAME_RESULT *R)
{
  if (R->E08Ok == 0) {
    return 0;
  }
  if ((R->After.Av1Fail != R->Before.Av1Fail) || (R->After.Av1Timeout != R->Before.Av1Timeout)) {
    return 0;
  }
  if ((R->After.Av1Last & 0x00001000u) == 0u) {
    return 0;
  }
  if ((R->After.Av1Last & 0x0007E000u) != 0u) {
    return 0;
  }
  return 1;
}

/* 驱动是否把这一帧判成了失败：栅栏没有等到、0xE08 读不到，或 AV1 的失败、超时计数增加。
   驱动只在这几种情况下复位引擎 1；计数没有增加而判据第三条不满足时（例如 Av1Last 不像
   完成字），没有复位可等，不等复位完成一行。 */
static inline int
Vpda1DriverFailed (const VPD_FRAME_RESULT *R)
{
  if ((R->FenceOk == 0) || (R->E08Ok == 0)) {
    return 1;
  }
  return ((R->After.Av1Fail != R->Before.Av1Fail) || (R->After.Av1Timeout != R->Before.Av1Timeout)) ? 1 : 0;
}

/* 一个表面的后处理器输出的 MD5：亮度可见区，再色度可见区的 U、V 两个分量。Width、Height
   是这一帧的显示宽高（DXVA 的 width、height），色度平面的起点仍按这一段的最大布局算。
   正文是纯逻辑段的 Vpda1SurfaceMd5，单测对同一份字节核对两种取法。 */
static inline void
Vpda1OutputMd5 (const VPDA1_DEC *D, uint32_t Surface, uint32_t Width, uint32_t Height,
                char Hex[VPA_MD5_HEX_BYTES])
{
  Vpda1SurfaceMd5 ((const uint8_t *)D->Pp[Surface].Cpu, D->Stride, (size_t)D->Layout.Pp.ChromaOffset,
                   Width, Height, D->BitDepth, Hex);
}

/* 一个平面（Plane 0 是亮度、1 是 U、2 是 V）按可见区算 MD5，诊断行用。分量的起点与
   相邻样本的字节数同 Vpda1OutputMd5：8 位色度每样本 2 字节、10 位每样本 4 字节。 */
static inline void
Vpda1PlaneMd5 (const VPDA1_DEC *D, uint32_t Surface, uint32_t Plane, uint32_t Width, uint32_t Height,
               char Hex[VPA_MD5_HEX_BYTES])
{
  const uint8_t *Base = (const uint8_t *)D->Pp[Surface].Cpu;
  const uint8_t *Chroma = Base + (size_t)D->Layout.Pp.ChromaOffset;
  VPA_MD5        M;
  uint8_t        Digest[VPA_MD5_DIGEST_BYTES];
  uint32_t       Ten = (D->BitDepth == VCODEC_AV1_BIT_DEPTH_10) ? 1u : 0u;

  VpaMd5Init (&M);
  if (Plane == 0u) {
    Vpda1Md5Plane (&M, Base, D->Stride, Height, Width, D->BitDepth, Ten ? 2u : 1u, 0u);
  } else {
    Vpda1Md5Plane (&M, Chroma, D->Stride, (Height + 1u) / 2u, (Width + 1u) / 2u, D->BitDepth,
                   Ten ? 4u : 2u, (Plane == 1u) ? 0u : (Ten ? 2u : 1u));
  }
  VpaMd5Final (&M, Digest);
  VpaMd5Hex (Digest, Hex);
}

/* 一个平面里整行仍是提交前填充值的行数（这些行没有被单元写过）。Plane 0 是亮度，
   1 是色度；一行的字节数是后处理器输出的行距。 */
static inline uint32_t
Vpda1FillRows (const VPDA1_DEC *D, uint32_t Surface, uint32_t Plane)
{
  const uint8_t *Base = (const uint8_t *)D->Pp[Surface].Cpu;
  const uint8_t *P0 = (Plane == 0u) ? Base : (Base + (size_t)D->Layout.Pp.ChromaOffset);
  uint32_t       Rows = (Plane == 0u) ? D->HeightAligned : (D->HeightAligned / 2u);
  uint32_t       Count = 0u;
  uint32_t       Row;
  uint32_t       Col;

  for (Row = 0u; Row < Rows; Row++) {
    const uint8_t *P = P0 + (size_t)Row * D->Stride;

    for (Col = 0u; Col < D->Stride; Col++) {
      if (P[Col] != VPD_FILL_BYTE) {
        break;
      }
    }
    if (Col == D->Stride) {
      Count++;
    }
  }
  return Count;
}

/* 可见高度之下、对齐高度之内的行里，被单元写过的行数。对齐高度按 8 行取整
   （VCODEC_AV1_PP_HEIGHT_ALIGN），所以这一段最多 7 行亮度、4 行色度。 */
static inline uint32_t
Vpda1RowsBelowWritten (const VPDA1_DEC *D, uint32_t Surface, uint32_t Plane, uint32_t Height,
                       uint32_t *TotalOut)
{
  const uint8_t *Base = (const uint8_t *)D->Pp[Surface].Cpu;
  const uint8_t *P0 = (Plane == 0u) ? Base : (Base + (size_t)D->Layout.Pp.ChromaOffset);
  uint32_t       Visible = (Plane == 0u) ? Height : ((Height + 1u) / 2u);
  uint32_t       PlaneRows = (Plane == 0u) ? D->HeightAligned : (D->HeightAligned / 2u);
  uint32_t       Count = 0u;
  uint32_t       Row;
  uint32_t       Col;

  *TotalOut = (Visible < PlaneRows) ? (PlaneRows - Visible) : 0u;
  for (Row = Visible; Row < PlaneRows; Row++) {
    const uint8_t *P = P0 + (size_t)Row * D->Stride;

    for (Col = 0u; Col < D->Stride; Col++) {
      if (P[Col] != VPD_FILL_BYTE) {
        Count++;
        break;
      }
    }
  }
  return Count;
}

/* 每段第一帧的读数行（不论成败都写）：可见高度之下、对齐高度之内的行被写过的个数。
   这一行只作记录，不参与判据；-dump 不解码，写数为 0。 */
static inline void
Vpda1DiagRowsLine (VPDA1_DEC *D, int HaveSurface, uint32_t Surface, uint32_t Height, const char *Name)
{
  uint32_t Yw = 0u;
  uint32_t Yt = 0u;
  uint32_t Uw = 0u;
  uint32_t Ut = 0u;

  if (HaveSurface != 0) {
    Yw = Vpda1RowsBelowWritten (D, Surface, 0u, Height, &Yt);
    Uw = Vpda1RowsBelowWritten (D, Surface, 1u, Height, &Ut);
  } else {
    uint32_t Visible = Height;
    uint32_t VisibleUv = (Height + 1u) / 2u;

    Yt = (Visible < D->HeightAligned) ? (D->HeightAligned - Visible) : 0u;
    Ut = (VisibleUv < (D->HeightAligned / 2u)) ? (D->HeightAligned / 2u - VisibleUv) : 0u;
  }
  Info ("%s: diag: rows written below the visible height: y %u/%u, uv %u/%u", Name, Yw, Yt, Uw, Ut);
}

/*
 * 输出比对失败、作业已完成时的诊断，只写 INFO，不改判据：
 *   - 码流长度、tile 数与首 tile 的位置；输出面三个分量的 MD5 与整行仍是填充值的行数；
 *   - 本帧每个有效参考（最多 7 个）所指表面的输出 MD5，与输出相同时写明（输出等于某个
 *     参考面：单元没有解当前帧，或参考地址指向了输出面）；
 *   - 输出面两个平面第一行数据区的前 VPD_DIAG_BYTES 个字节（10 位为 P010 的字节）。
 */
static inline void
Vpda1OutputDiag (const VPDA1_DEC *D, const DXVA_PicParams_AV1 *Pp, uint32_t Surface, uint32_t StreamBytes,
                 uint32_t TileCount, const DXVA_Tile_AV1 *Tiles, const char *Name)
{
  char     Oy[VPA_MD5_HEX_BYTES];
  char     Ou[VPA_MD5_HEX_BYTES];
  char     Ov[VPA_MD5_HEX_BYTES];
  uint32_t Shown = 0u;
  uint32_t BytesPerSample = (D->BitDepth == VCODEC_AV1_BIT_DEPTH_10) ? 2u : 1u;
  uint32_t I;
  uint32_t Plane;

  Vpda1PlaneMd5 (D, Surface, 0u, Pp->width, Pp->height, Oy);
  Vpda1PlaneMd5 (D, Surface, 1u, Pp->width, Pp->height, Ou);
  Vpda1PlaneMd5 (D, Surface, 2u, Pp->width, Pp->height, Ov);
  Info ("%s: diag: stream %u byte(s) in %u tile(s), tile[0] at %u; output surface[%u] md5 y=%s u=%s v=%s; rows still "
        "at the fill byte 0x%02X: y %u/%u, uv %u/%u", Name, StreamBytes, TileCount,
        (Tiles != NULL) ? (unsigned)Tiles[0].DataOffset : 0u, Surface, Oy, Ou, Ov, VPD_FILL_BYTE,
        Vpda1FillRows (D, Surface, 0u), D->HeightAligned, Vpda1FillRows (D, Surface, 1u),
        D->HeightAligned / 2u);
  for (I = 0u; I < VCODEC_AV1_REFS_PER_FRAME; I++) {
    uint32_t Slot = (uint32_t)Pp->frame_refs[I].Index;
    uint32_t Tex;
    char     Ry[VPA_MD5_HEX_BYTES];
    char     Ru[VPA_MD5_HEX_BYTES];
    char     Rv[VPA_MD5_HEX_BYTES];

    if (Slot >= VCODEC_AV1_NUM_REF_FRAMES) {
      continue;
    }
    Tex = (uint32_t)Pp->RefFrameMapTextureIndex[Slot];
    if (Tex >= VPDA1_SURFACE_POOL) {
      continue;
    }
    if ((D->Surfaces[Tex].Valid == 0u) || (D->PpWidth[Tex] == 0u) || (D->PpHeight[Tex] == 0u)) {
      continue;
    }
    Vpda1PlaneMd5 (D, Tex, 0u, D->PpWidth[Tex], D->PpHeight[Tex], Ry);
    Vpda1PlaneMd5 (D, Tex, 1u, D->PpWidth[Tex], D->PpHeight[Tex], Ru);
    Vpda1PlaneMd5 (D, Tex, 2u, D->PpWidth[Tex], D->PpHeight[Tex], Rv);
    Info ("%s: diag: ref[%u] slot %u surface[%u] md5 y=%s u=%s v=%s%s", Name, I, Slot, Tex, Ry, Ru, Rv,
          ((strcmp (Ry, Oy) == 0) && (strcmp (Ru, Ou) == 0) && (strcmp (Rv, Ov) == 0))
              ? "; the output equals this reference"
              : "");
    Shown++;
  }
  if (Shown == 0u) {
    Info ("%s: diag: the frame has no valid reference; only the output rows are printed", Name);
  }
  for (Plane = 0u; Plane < 2u; Plane++) {
    char           What[48];
    const uint8_t *Base = (const uint8_t *)D->Pp[Surface].Cpu;
    const uint8_t *P = (Plane == 0u) ? Base : (Base + (size_t)D->Layout.Pp.ChromaOffset);

    snprintf (What, sizeof (What), "output surface[%u]", Surface);
    VpdDiagRow (Name, What, Plane, 0u, P, Pp->width * BytesPerSample);
  }
}

/*
 * -save：输出比对失败的帧把当前表面的后处理器输出按可见尺寸写成文件，路径由 -save 的
 * 目录与 "<段名>-<帧号>" 拼成。8 位写 NV12（亮度在前、色度在后，行距等于宽度）；10 位
 * 的输出本身就是 P010（16 位样值、10 位在高端），原样按 16 位小端写出，与参照解码器
 * 解出的 P010 同口径，不做 VP9 与 HEVC 那种紧凑 10 位的拆包。没有被单元写过的区域仍是
 * 提交前填的 0xCD。返回 1 = 写成；0 = 打不开或写失败，调用方写一行 INFO。
 */
static inline int
Vpda1SaveSurface (APP *A, VPDA1_DEC *D, uint32_t Surface, uint32_t Width, uint32_t Height, const char *Name)
{
  char           Path[520];
  FILE          *F;
  const uint8_t *Base = (const uint8_t *)D->Pp[Surface].Cpu;
  const uint8_t *Chroma = Base + (size_t)D->Layout.Pp.ChromaOffset;
  uint32_t       Ten = (D->BitDepth == VCODEC_AV1_BIT_DEPTH_10) ? 1u : 0u;
  uint32_t       Row;
  int            Ok = 1;

  (void)snprintf (Path, sizeof (Path), "%s\\%s.%s", A->SaveDir, Name, (Ten != 0u) ? "p010" : "nv12");
  F = fopen (Path, "wb");
  if (F == NULL) {
    Info ("av1: cannot open %s for the failed frame", Path);
    return 0;
  }
  for (Row = 0u; (Row < Height) && (Ok != 0); Row++) {
    if (fwrite (Base + (size_t)Row * D->Stride, 1u, (size_t)Width * (Ten ? 2u : 1u), F)
        != (size_t)Width * (Ten ? 2u : 1u)) {
      Ok = 0;
    }
  }
  for (Row = 0u; (Ok != 0) && (Row < ((Height + 1u) / 2u)); Row++) {
    if (fwrite (Chroma + (size_t)Row * D->Stride, 1u, (size_t)Width * (Ten ? 2u : 1u), F)
        != (size_t)Width * (Ten ? 2u : 1u)) {
      Ok = 0;
    }
  }
  if (fclose (F) != 0) {
    Ok = 0;
  }
  if (Ok != 0) {
    Info ("av1: the failed frame was saved as %s in %s", (Ten != 0u) ? "P010" : "NV12", Path);
  } else {
    Info ("av1: writing the failed frame to %s failed", Path);
  }
  return Ok;
}

/* 一帧：prepare → 拷码流 → build（补零）→ 提交 → 信号栅栏 → 等 CPU（5 秒）→ 读 0xE08
   → 查护栏 → 五条都满足时 finish 与 surface_commit。返回 1 = 设备侧三条判据都满足；
   0 = 至少一条不满足（或库拒绝、提交没成功），读数都留在 Res 里。输出 MD5 由
   Vpda1FrameTest 按参照做。 */
static int
Vpda1Frame (APP *A, VPDA1_DEC *D, const VPDA1_ITEM *Item, VPDA1_RESULT *Res)
{
  DXVA_PicParams_AV1                Pic;
  VCODEC_AV1_BUILD_IN               Bi;
  VCODEC_AV1_FRAME                  Frame;
  VCODEC_LAYOUT_ERROR               Le;
  VCODEC_AV1_ERROR                  Be;
  RKG_VID_SUB_PRIV                  Sp;
  D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU Sg;
  const uint8_t                    *SrcCdf;
  VPD_FRAME_RESULT                 *R = &Res->R;
  NTSTATUS                          Nt;
  NTSTATUS                          SigNt;
  NTSTATUS                          E08Nt = 0;
  int32_t                           E08Status = 0;
  UINT                              PrivSize = 0u;
  uint64_t                          OutAddr;
  uint32_t                          Curr;
  uint32_t                          I;
  uint32_t                          Ret;
  int                               OkCore;

  memset (Res, 0, sizeof (*Res));
  R->GuardOk = 1;
  R->E08Ok = 1;
  memcpy (&Pic, &Item->Dx.Pic, sizeof (Pic));
  Curr = (uint32_t)Pic.CurrPicTextureIndex;
  R->SurfaceIndex = Curr;
  R->SurfaceIndexOk = (Curr < VPDA1_SURFACE_POOL) ? 1 : 0;
  if (R->SurfaceIndexOk == 0) {
    snprintf (Res->EarlyText, sizeof (Res->EarlyText),
              "CurrPicTextureIndex %u is outside 0..%u (the surface pool holds %u); the frame was not submitted",
              Curr, (unsigned)(VPDA1_SURFACE_POOL - 1u), (unsigned)VPDA1_SURFACE_POOL);
    Res->EarlyWhy = Res->EarlyText;
    Info ("av1: %s", Res->EarlyText);
    return 0;
  }
  if ((Item->StreamBytes == 0u) || ((uint64_t)Item->StreamBytes > D->Stream.Bytes)) {
    snprintf (Res->EarlyText, sizeof (Res->EarlyText), "the frame has %u byte(s), the stream block holds %llu",
              (unsigned)Item->StreamBytes, (unsigned long long)D->Stream.Bytes);
    Res->EarlyWhy = Res->EarlyText;
    Info ("av1: %s", Res->EarlyText);
    return 0;
  }
  if (Item->Dx.TileCount == 0u) {
    snprintf (Res->EarlyText, sizeof (Res->EarlyText), "the frame has no tile");
    Res->EarlyWhy = Res->EarlyText;
    Info ("av1: %s", Res->EarlyText);
    return 0;
  }

  memset (D->Stream.Cpu, 0, (size_t)D->Stream.Bytes);
  memcpy (D->Stream.Cpu, Item->Stream, Item->StreamBytes);
  VpdGuardFill (&D->Stream);
  memset (D->Pp[Curr].Cpu, VPD_FILL_BYTE, (size_t)D->Pp[Curr].Bytes);
  VpdGuardFill (&D->Pp[Curr]);

  SrcCdf = Vpda1CdfSource (&Pic, D->Surfaces);
  vcodec_av1_cdf_prepare (&Pic, SrcCdf, (uint8_t *)D->Job.Cpu + D->Layout.Job.CdfIn.Offset);

  OutAddr = (Item->OutputAddr != 0u) ? Item->OutputAddr : D->Pp[Curr].Gpu;
  memset (&Bi, 0, sizeof (Bi));
  Bi.Pp = &Pic;
  Bi.Tiles = Item->Dx.Tile;
  Bi.TileCount = Item->Dx.TileCount;
  Bi.StreamGpu = (uint32_t)D->Stream.Gpu;
  Bi.StreamCpu = (uint8_t *)D->Stream.Cpu;
  Bi.StreamLength = Item->StreamBytes;
  Bi.StreamCapacity = (uint32_t)D->Stream.Bytes;
  Bi.Surfaces = D->Surfaces;
  Bi.OutputAddr = OutAddr;
  Bi.OutputStride = D->Stride;
  Bi.OutputHeightAligned = D->HeightAligned;
  Bi.OutputFormat = (D->BitDepth == VCODEC_AV1_BIT_DEPTH_10) ? VCODEC_AV1_PP_FORMAT_P010
                                                             : VCODEC_AV1_PP_FORMAT_NV12;
  Bi.DecGpu = D->Dec.Gpu;
  Bi.DecCpu = (uint8_t *)D->Dec.Cpu;
  Bi.CdfInGpu = D->Job.Gpu + D->Layout.Job.CdfIn.Offset;
  Bi.CdfOutGpu = D->Job.Gpu + D->Layout.Job.CdfOut.Offset;
  Bi.Priv = &Sp;
  Bi.ResvStart = D->ResvStart;
  Bi.ResvSize = D->ResvSize;
  Bi.TimeoutThreshold = Item->TimeoutThreshold;
  /* 解码器级布局：解码缓冲按它建，库核对本帧装得下并取它的各段偏移。 */
  Bi.DecoderLayout = &D->Layout;
  Ret = vcodec_av1_build_ex (&Bi, &Res->Bo, &Be);
  if (Ret != VCODEC_AV1_BUILD_OK) {
    R->BuildCode = Ret;
    R->Field = Be.Field;
    R->FieldValue = Be.Value;
    if (Ret == VCODEC_AV1_BUILD_REJ_WTAB) {
      Info ("av1: vcodec_av1_build_ex refused %s = %u (%s) reg 0x%03X check %s", (Be.Field != NULL) ? Be.Field : "?",
            Be.Value, vcodec_av1_build_reason_name (Ret), (unsigned)Be.Reg, vcodec_wtab_reason_name (Be.SubCode));
    } else {
      Info ("av1: vcodec_av1_build_ex refused %s = %u (%s)", (Be.Field != NULL) ? Be.Field : "?", Be.Value,
            vcodec_av1_build_reason_name (Ret));
    }
    return 0;
  }
  R->Entries = Sp.Count;
  R->AddrEntries = 0u;
  for (I = 0u; I < Sp.Count; I++) {
    if ((Sp.Entry[I].Flags & RKG_VID_REG_F_IOVA) != 0u) {
      R->AddrEntries++;
    }
  }
  if (((A->Av1Exp & VPDA1_EXP_ERRRES1) != 0u) && (Pic.format.frame_type == 1u) && (Pic.primary_ref_frame == 7u) &&
      (Pic.coding.use_ref_frame_mvs != 0u)) {
    for (I = 0u; I < Sp.Count; I++) {
      if ((Sp.Entry[I].Reg == VPDA1_REG5_OFFSET) && ((Sp.Entry[I].Flags & RKG_VID_REG_F_IOVA) == 0u)) {
        uint32_t Old = Sp.Entry[I].Value;

        Sp.Entry[I].Value = Old | VPDA1_REG5_ERRRES;
        Info ("%s-%u: exp: error_resilient %u -> 1 (reg 0x%03X 0x%08X -> 0x%08X; frame_type 1, primary_ref_frame 7, "
              "use_ref_frame_mvs 1)", D->Seg->Name, (unsigned)Item->Index, (unsigned)((Old & VPDA1_REG5_ERRRES) >> 2),
              (unsigned)VPDA1_REG5_OFFSET, Old, Sp.Entry[I].Value);
        break;
      }
    }
  }
  memset (&Frame, 0, sizeof (Frame));
  if (vcodec_av1_state_derive (&Pic, D->Surfaces, &Frame, &Le) != VCODEC_AV1_STATE_OK) {
    R->BuildCode = VCODEC_AV1_BUILD_REJ_STATE;
    R->Field = Le.Field;
    R->FieldValue = Le.Value;
    Info ("av1: vcodec_av1_state_derive refused %s = %u", (Le.Field != NULL) ? Le.Field : "?", Le.Value);
    return 0;
  }

  if (VideoState (A, &R->Before, &E08Nt, &E08Status) == 0) {
    R->E08Ok = 0;
    R->E08Stage = "before the submission";
    R->E08Nt = E08Nt;
    R->E08Status = E08Status;
    Info ("av1: Escape 0xE08 VIDEO_STATE is not readable before the submission: nt=%s status=0x%08lX; the job counters "
          "cannot be compared", NtStr (E08Nt), (unsigned long)(ULONG)E08Status);
  }
  A->StepLen = 0u;
  A->Step[0] = '\0';
  Nt = VidSubmit (A, &Sp, VP_CMD_BYTES, &PrivSize);
  R->SubmitNt = Nt;
  R->SubmitOk = (Nt == 0) ? 1 : 0;
  if (R->SubmitOk == 0) {
    Info ("av1: the submission returned %s%s; the write table has %u entries and %u of them are addresses",
          NtStr (Nt), VpdNtMeaning (Nt), R->Entries, R->AddrEntries);
    if (Nt == VPD_NT_GPU_EXCEPTION) {
      A->DeviceLost = 1;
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
    Info ("av1: D3DKMTSignalSynchronizationObjectFromGpu(fence %llu) failed: nt=%s",
          (unsigned long long)R->FenceValue, NtStr (SigNt));
  }
  R->FenceOk = VpdFenceWait (A, D->hFence, R->FenceValue, &R->FenceMs);
  (void)StepRead (A);
  if (VideoState (A, &R->After, &E08Nt, &E08Status) == 0) {
    R->E08Ok = 0;
    if (R->E08Stage == NULL) {
      R->E08Stage = "after the submission";
      R->E08Nt = E08Nt;
      R->E08Status = E08Status;
    }
    Info ("av1: Escape 0xE08 VIDEO_STATE is not readable after the submission: nt=%s status=0x%08lX; the job counters "
          "cannot be judged", NtStr (E08Nt), (unsigned long)(ULONG)E08Status);
  }
  R->Last = R->After.Last;
  VpdJobLine (A, R);
  R->StateOk = Vpda1StateOk (R);

  R->GuardOk = VpdGuardCheck (&D->Stream, "av1 stream", 0xFFFFFFFFu, R) &
               VpdGuardCheck (&D->Dec, "av1 decoder block", 0xFFFFFFFFu, R) &
               VpdGuardCheck (&D->Job, "av1 job block", 0xFFFFFFFFu, R);
  for (I = 0u; I < VPDA1_SURFACE_POOL; I++) {
    R->GuardOk = R->GuardOk & VpdGuardCheck (&D->Ref[I], "av1 reference surface", I, R);
    R->GuardOk = R->GuardOk & VpdGuardCheck (&D->Pp[I], "av1 output surface", I, R);
  }

  if ((R->SubmitOk != 0) && (R->FenceOk != 0) && (R->StateOk != 0) && (R->GuardOk != 0)) {
    vcodec_av1_cdf_finish (&Pic, SrcCdf, (const uint8_t *)D->Job.Cpu + D->Layout.Job.CdfOut.Offset,
                           D->Surfaces[Curr].Cdf);
    vcodec_av1_surface_commit (&Pic, D->Surfaces, &Frame, D->Surfaces[Curr].LumaAddr,
                               D->Surfaces[Curr].ChromaAddr, D->Surfaces[Curr].MvAddr,
                               D->Surfaces[Curr].Cdf);
    D->PpWidth[Curr] = Pic.width;
    D->PpHeight[Curr] = Pic.height;
  }

  OkCore = R->FenceOk && R->StateOk && R->GuardOk;
  return OkCore;
}

/* 等 AV1 的复位完成一行：驱动对错误位、硬件超时与页错误都会复位引擎 1，行首是
   "vdec: engine 1 (node 2): engine reset (...)"，与 vdec0 的 "vdec: engine reset (...)"
   不同。上限 VPDA1_RESET_WAIT_MS，与 H.264 的 fault_hwtimeout 等复位一致。 */
static inline int
Vpda1WaitResetDone (APP *A, const char *Name)
{
  DWORD       T0 = GetTickCount ();
  const char *Hit = NULL;
  const char *Begin;

  for (;;) {
    (void)StepRead (A);
    Hit = LineFind (A, A->Step, "engine 1 (node 2): engine reset (", " done: ", 0);
    if ((Hit != NULL) || ((GetTickCount () - T0) >= VPDA1_RESET_WAIT_MS)) {
      break;
    }
    Sleep (VP_POLL_MS);
  }
  if (Hit == NULL) {
    Info ("%s: no \"vdec: engine 1 (node 2): engine reset (...) done\" line within %u ms after the failed frame: the next "
          "frame may be submitted while the AV1 unit is still being reset", Name, VPDA1_RESET_WAIT_MS);
    return 0;
  }
  Begin = LineFind (A, A->Step, "engine 1 (node 2): engine reset (", " step(s)", 0);
  if (Begin != NULL) {
    Info ("%s: log: %s", Name, OneLine (Begin));
  }
  Info ("%s: log: %s (waited %lu ms)", Name, OneLine (Hit), (unsigned long)(GetTickCount () - T0));
  return 1;
}

/* 一帧在设备上失败之后：先打出驱动为本进程写下的失败行与 AV1 页错误行，再等 AV1 的复位
   完成。返回 1 = 复位完成行在 VPDA1_RESET_WAIT_MS 内出现；0 = 没有出现。 */
static inline int
Vpda1AfterDeviceFailure (APP *A, const char *Name)
{
  const char *Hit;

  Hit = LineFind (A, A->Step, "vdec: job ", " failed (", 1);
  if (Hit != NULL) {
    Info ("%s: log: %s", Name, OneLine (Hit));
  }
  Hit = LineFind (A, A->Step, "AV1 page fault", "pid ", 1);
  if (Hit != NULL) {
    Info ("%s: log: %s", Name, OneLine (Hit));
  }
  return Vpda1WaitResetDone (A, Name);
}

/*
 * 一帧的输出行与收尾：五条判据里第一条不满足的说明写进 Why，随后打一行 TEST 与几行
 * INFO。OutputOk 是输出比对（内置段比向量头里的 MD5、-file 比 -md5 的清单）的结论，
 * OutputWhy 是它不满足时的说明，两个来源各写自己的比较对象；HaveMd5 为 0 表示这一帧
 * 没有显示，Hex 是这一帧的摘要（只作诊断行用，没有摘要时为空串）。FAIL 行写哪条不符与
 * 读数。输出比对失败时另写几行 diag（只作判读，不参与判据），-save 给了目录时把该帧写成
 * 文件。每段的第一帧不论成败再写一行对齐高度之下的读数。WhyOut 非空时把 TEST 行上的那段
 * 说明也写进去（-file 的段落结论用它当原因）。返回 1 = 五条判据都满足。
 */
static int
Vpda1FrameReport (APP *A, VPDA1_DEC *D, const VPDA1_ITEM *Item, const VPDA1_RESULT *Res, int HaveMd5,
                  const char *Hex, int OutputOk, const char *OutputWhy, char *WhyOut, size_t WhyOutCap)
{
  VPD_FRAME_RESULT R = Res->R;
  VPD_FRAME_RESULT R2 = R;
  char             Name[160];
  char             Why[640];
  int              Ok;
  int              ResetOk = 1;

  snprintf (Name, sizeof (Name), "%s-%u", D->Seg->Name, (unsigned)Item->Index);
  R.OutputOk = OutputOk;
  if ((R.BuildCode == 0u) && (R.SubmitOk != 0) && ((R.FenceOk == 0) || (R.StateOk == 0)) &&
      (Vpda1DriverFailed (&R) != 0)) {
    ResetOk = Vpda1AfterDeviceFailure (A, Name);
  }
  Ok = ((R.BuildCode == 0u) && (Res->EarlyWhy == NULL) && R.SubmitOk && R.FenceOk && R.StateOk && OutputOk &&
        R.GuardOk && ResetOk) ? 1 : 0;

  Why[0] = '\0';
  if (Res->EarlyWhy != NULL) {
    snprintf (Why, sizeof (Why), "%s", Res->EarlyWhy);
  } else if (R.BuildCode != 0u) {
    snprintf (Why, sizeof (Why), "library refused %s = %u (%s)", (R.Field != NULL) ? R.Field : "?", R.FieldValue,
              vcodec_av1_build_reason_name (R.BuildCode));
  } else if (R.SubmitOk == 0) {
    snprintf (Why, sizeof (Why), "submit returned %s (entries %u, addresses %u)%s", NtStr (R.SubmitNt),
              R2.Entries, R2.AddrEntries, VpdNtMeaning (R.SubmitNt));
  } else if (R.FenceOk == 0) {
    snprintf (Why, sizeof (Why), "fence %llu not reached within %u ms (signal nt=%s, wait after %lu ms)",
              (unsigned long long)R2.FenceValue, VPD_FRAME_MS, NtStr (R2.SignalNt), (unsigned long)R2.FenceMs);
  } else if (R.StateOk == 0) {
    if (R2.E08Ok == 0) {
      snprintf (Why, sizeof (Why), "Escape 0xE08 VIDEO_STATE is not readable %s: nt=%s status=0x%08lX; the job counters "
                "cannot be judged", (R2.E08Stage != NULL) ? R2.E08Stage : "", NtStr (R2.E08Nt),
                (unsigned long)(ULONG)R2.E08Status);
    } else {
      snprintf (Why, sizeof (Why), "state: av1 fail %u->%u, timeout %u->%u, last=0x%08X (want bit12 set and bits 13..18 "
                "clear)%s%s", R2.Before.Av1Fail, R2.After.Av1Fail, R2.Before.Av1Timeout, R2.After.Av1Timeout,
                R2.After.Av1Last, (R2.JobNotExecuted != 0) ? "; the driver did not execute this frame" : "",
                (Vpda1DriverFailed (&R2) == 0) ? "; the driver counted no failure, so no AV1 reset was awaited" : "");
    }
  } else if (OutputOk == 0) {
    if (HaveMd5 == 0) {
      snprintf (Why, sizeof (Why), "the frame is not displayed and has no MD5 reference");
    } else {
      snprintf (Why, sizeof (Why), "%s", (OutputWhy != NULL) ? OutputWhy : "the output differs");
    }
  } else if (R.GuardOk == 0) {
    if (R2.GuardBlock != NULL) {
      if (R2.GuardIndex != 0xFFFFFFFFu) {
        snprintf (Why, sizeof (Why), "the guard page of %s %u changed at byte %u: read 0x%02X, want 0xA5 (GPU "
                  "address 0x%llX)", R2.GuardBlock, R2.GuardIndex, R2.GuardByte, (unsigned)R2.GuardValue,
                  (unsigned long long)R2.GuardGpu);
      } else {
        snprintf (Why, sizeof (Why), "the guard page of %s changed at byte %u: read 0x%02X, want 0xA5 (GPU "
                  "address 0x%llX)", R2.GuardBlock, R2.GuardByte, (unsigned)R2.GuardValue,
                  (unsigned long long)R2.GuardGpu);
      }
    } else {
      snprintf (Why, sizeof (Why), "a guard page changed, but the failing block was not recorded");
    }
  }
  if (ResetOk == 0) {
    if (Why[0] != '\0') {
      strncat (Why, "; the AV1 reset did not finish after the failed frame", sizeof (Why) - strlen (Why) - 1u);
    } else {
      snprintf (Why, sizeof (Why), "the AV1 reset did not finish after the failed frame");
    }
  }
  Test (Name, Ok, Why);
  if ((Res->EarlyWhy == NULL) && (R.BuildCode == 0u)) {
    Info ("%s: entries=%u addresses=%u; primary_ref=%u default_cdf=%u missing_refs=0x%04X tiles=%u tile_size_bytes=%u "
          "grain=%u", Name, R2.Entries, R2.AddrEntries, (unsigned)Res->Bo.PrimaryRefTexture, (unsigned)Res->Bo.DefaultCdf,
          (unsigned)Res->Bo.MissingRefs, (unsigned)Res->Bo.TileCount, (unsigned)Res->Bo.TileSizeBytes,
          (unsigned)Res->Bo.ApplyGrain);
  }
  Info ("%s: stream va=0x%llX size=%llu; decoder block va=0x%llX; job block va=0x%llX; surface pool %u", Name,
        (unsigned long long)D->Stream.Gpu, (unsigned long long)D->Stream.Bytes,
        (unsigned long long)D->Dec.Gpu, (unsigned long long)D->Job.Gpu, (unsigned)VPDA1_SURFACE_POOL);
  if (R2.SurfaceIndexOk != 0) {
    Info ("%s: surface[%u] luma va=0x%llX chroma va=0x%llX mv va=0x%llX; output va=0x%llX; stride %u aligned height %u "
          "bit depth %u; md5 %s", Name, R2.SurfaceIndex,
          (unsigned long long)D->Surfaces[R2.SurfaceIndex].LumaAddr,
          (unsigned long long)D->Surfaces[R2.SurfaceIndex].ChromaAddr,
          (unsigned long long)D->Surfaces[R2.SurfaceIndex].MvAddr,
          (unsigned long long)D->Pp[R2.SurfaceIndex].Gpu, D->Stride, D->HeightAligned, D->BitDepth,
          (HaveMd5 != 0) ? Hex : "(hidden)");
  }
  Info ("%s: fence %llu in %lu ms; av1 fail %u->%u timeout %u->%u last=0x%08X%s%s", Name,
        (unsigned long long)R2.FenceValue, (unsigned long)R2.FenceMs, R2.Before.Av1Fail, R2.After.Av1Fail,
        R2.Before.Av1Timeout, R2.After.Av1Timeout, R2.After.Av1Last,
        (R2.E08Ok != 0) ? "" : " (0xE08 not read)", VpJobNote (R2.JobFound, R2.JobSearched));
  if (R2.JobFound != 0) {
    Info ("%s: log: job done (%s) in %llu us%s", Name, R2.JobVerdict, R2.JobUs,
          (R2.JobNotExecuted != 0) ? ", not executed" : "");
  }
  if ((Res->EarlyWhy == NULL) && (R.BuildCode == 0u) && (R.SubmitOk != 0) && (R.FenceOk != 0) &&
      (R.SurfaceIndexOk != 0) && (OutputOk == 0)) {
    Vpda1OutputDiag (D, &Item->Dx.Pic, R.SurfaceIndex, Item->StreamBytes, Item->Dx.TileCount, Item->Dx.Tile, Name);
  }
  if ((OutputOk == 0) && (R.SurfaceIndexOk != 0) && (A->SaveDir[0] != '\0')) {
    (void)Vpda1SaveSurface (A, D, R.SurfaceIndex, Item->Dx.Pic.width, Item->Dx.Pic.height, Name);
  }
  if (Item->Index == 0u) {
    Vpda1DiagRowsLine (D, R.SurfaceIndexOk, R.SurfaceIndex, Item->Dx.Pic.height, Name);
  }
  if (WhyOut != NULL) {
    snprintf (WhyOut, WhyOutCap, "%s", Why);
  }
  return Ok;
}

/* 一帧并判（内置段）：显示帧把后处理器输出的 MD5 与向量头里的参照比，隐藏帧不比输出，
   其余四条照判；输出行与收尾由 Vpda1FrameReport 写。 */
static void
Vpda1FrameTest (APP *A, VPDA1_DEC *D, const VPDA1_SEG *S, const VPDA1_ITEM *Item)
{
  VPDA1_RESULT     Res;
  VPD_FRAME_RESULT R;
  char             Name[160];
  char             Hex[VPA_MD5_HEX_BYTES];
  char             Why[640];
  char             OutputWhy[640];
  int              Ok;
  int              OutputOk = 1;
  int              HaveMd5 = 0;

  Why[0] = '\0';
  snprintf (Name, sizeof (Name), "%s-%u", S->Name, (unsigned)Item->Index);
  if (Item->Dx.Submit == 0u) {
    uint32_t Surface = Item->Dx.Surface;

    if (Surface >= VPDA1_SURFACE_POOL) {
      snprintf (Why, sizeof (Why), "show_existing_frame points at surface %u, outside 0..%u", Surface,
                (unsigned)(VPDA1_SURFACE_POOL - 1u));
      Test (Name, 0, Why);
      return;
    }
    if (Item->DisplayIndex >= S->DisplayCount) {
      snprintf (Why, sizeof (Why), "show_existing_frame has display index %u, the vector header has %u MD5 line(s)",
                (unsigned)Item->DisplayIndex, (unsigned)S->DisplayCount);
      Test (Name, 0, Why);
      return;
    }
    if ((D->PpWidth[Surface] == 0u) || (D->PpHeight[Surface] == 0u)) {
      snprintf (Why, sizeof (Why), "show_existing_frame points at surface %u, which has no successful output yet",
                Surface);
      Test (Name, 0, Why);
      return;
    }
    Vpda1OutputMd5 (D, Surface, D->PpWidth[Surface], D->PpHeight[Surface], Hex);
    Ok = (strcmp (Hex, S->Md5[Item->DisplayIndex]) == 0) ? 1 : 0;
    if (Ok == 0) {
      snprintf (Why, sizeof (Why), "show_existing_frame: surface %u output md5 %s differs from the expected %s",
                Surface, Hex, S->Md5[Item->DisplayIndex]);
    }
    Test (Name, Ok, Why);
    Info ("%s: show_existing_frame surface[%u]; output md5 %s", Name, Surface, Hex);
    if (Ok == 0) {
      char Dy[VPA_MD5_HEX_BYTES];
      char Du[VPA_MD5_HEX_BYTES];
      char Dv[VPA_MD5_HEX_BYTES];

      Vpda1PlaneMd5 (D, Surface, 0u, D->PpWidth[Surface], D->PpHeight[Surface], Dy);
      Vpda1PlaneMd5 (D, Surface, 1u, D->PpWidth[Surface], D->PpHeight[Surface], Du);
      Vpda1PlaneMd5 (D, Surface, 2u, D->PpWidth[Surface], D->PpHeight[Surface], Dv);
      Info ("%s: diag: show_existing surface[%u] md5 y=%s u=%s v=%s; rows still at the fill byte 0x%02X: y %u/%u, "
            "uv %u/%u", Name, Surface, Dy, Du, Dv, VPD_FILL_BYTE, Vpda1FillRows (D, Surface, 0u), D->HeightAligned,
            Vpda1FillRows (D, Surface, 1u), D->HeightAligned / 2u);
      if (A->SaveDir[0] != '\0') {
        (void)Vpda1SaveSurface (A, D, Surface, D->PpWidth[Surface], D->PpHeight[Surface], Name);
      }
    }
    return;
  }

  memset (&Res, 0, sizeof (Res));
  (void)Vpda1Frame (A, D, Item, &Res);
  R = Res.R;
  if (Item->Display != 0u) {
    HaveMd5 = 1;
    if (Item->DisplayIndex >= S->DisplayCount) {
      snprintf (Why, sizeof (Why), "display index %u is outside the %u MD5 line(s)", (unsigned)Item->DisplayIndex,
                (unsigned)S->DisplayCount);
      Test (Name, 0, Why);
      return;
    }
    if (R.SurfaceIndexOk != 0) {
      Vpda1OutputMd5 (D, R.SurfaceIndex, Item->Dx.Pic.width, Item->Dx.Pic.height, Hex);
      OutputOk = (strcmp (Hex, S->Md5[Item->DisplayIndex]) == 0) ? 1 : 0;
      if (OutputOk == 0) {
        snprintf (OutputWhy, sizeof (OutputWhy), "output md5 %s differs from the expected %s (stride %u, aligned height "
                  "%u, bit depth %u)", Hex, S->Md5[Item->DisplayIndex], D->Stride, D->HeightAligned, D->BitDepth);
      }
    } else {
      OutputOk = 0;
      Hex[0] = '\0';
    }
  }
  (void)Vpda1FrameReport (A, D, Item, &Res, HaveMd5, Hex, OutputOk, OutputWhy, NULL, 0u);
}

/* ---- 一段 ------------------------------------------------------------------------------------------------------ */

typedef struct {
  APP        *A;
  VPDA1_DEC  *D;
  const VPDA1_SEG *S;
} VPDA1_RUN;

static int
Vpda1RunVisit (void *Ctx, const VPDA1_ITEM *Item, char *Why, size_t Cap)
{
  VPDA1_RUN *Run = (VPDA1_RUN *)Ctx;

  (void)Why;
  (void)Cap;
  Vpda1FrameTest (Run->A, Run->D, Run->S, Item);
  return 1;
}

/* 解一段：设备出错时先重建，再预解析、建缓冲、逐帧提交。 */
static void
Vpda1RunSeg (APP *A, VPDA1_CTX *C, const VPDA1_SEG *S)
{
  VPDA1_MAX M;
  VPDA1_DEC D;
  VPDA1_RUN Run;
  char      Why[640];
  char      Name[160];

  snprintf (Name, sizeof (Name), "%s-init", S->Name);
  if (A->DeviceLost != 0) {
    if (Vpda1Rebuild (A, C, S->Name) == 0) {
      Test (Name, 0, "the device or the node 2 context could not be rebuilt (see the INFO lines above)");
      return;
    }
  }
  if (Vpda1MaxPass (S, &M, Why, sizeof (Why)) == 0) {
    Info ("av1: %s: %s", S->Name, Why);
    Test (Name, 0, Why);
    return;
  }
  if (Vpda1DecInit (A, &D, S, &M, Why, sizeof (Why)) == 0) {
    Info ("av1: %s: %s", S->Name, Why);
    Test (Name, 0, Why);
    return;
  }
  Run.A = A;
  Run.D = &D;
  Run.S = S;
  if (Vpda1Walk (S, Vpda1RunVisit, &Run, Why, sizeof (Why)) == 0) {
    Info ("av1: %s: %s", S->Name, Why);
    Test (Name, 0, Why);
  }
  Vpda1DecDestroy (A, &D);
}

/* ---- -av1 组 --------------------------------------------------------------------------------------------------- */

static void
Vpda1SegFromBuiltin (VPDA1_SEG *S, const VDVA1_SEGMENT *B)
{
  S->Name = B->Name;
  S->Width = B->Width;
  S->Height = B->Height;
  S->BitDepth = B->BitDepth;
  S->FrameCount = B->FrameCount;
  S->DisplayCount = B->DisplayCount;
  S->Ivf = B->Ivf;
  S->IvfBytes = B->IvfBytes;
  S->UnitBytes = B->UnitBytes;
  S->Md5 = B->Md5;
  /* 内置向量没有时间单元表：走 IVF 的帧表一条路，序号从 0 起。 */
  S->Units       = NULL;
  S->UnitCount   = 0u;
  S->UnitFirst   = 0u;
  S->UnitKind    = VPA_UNIT_IVF;
  S->IndexBase   = 0u;
  S->DisplayBase = 0u;
}

/* -av1：内置八段逐段解。-file 给的一份由 vdecprobe_filedec.h 的 RunAv1File 解（段由
   vdecprobe_conffile.h 的 VcfBuildAv1 建，输出按 I420 口径算 MD5 并对照，末尾写一行 CONF）。 */
static void
RunAv1Group (APP *A)
{
  VPDA1_CTX  Ctx;
  VPDA1_SEG  Seg;
#if VDVA1_SEGMENT_COUNT != 0
  uint32_t   I;
#endif

  /* 内置向量头为空时跳过内置的八段：vdecvecgen -av1 还没有生成它。 */
#if VDVA1_SEGMENT_COUNT == 0
  printf ("TEST av1 SKIP  the AV1 vector header is empty: vdecvecgen -av1 has not been run\n");
  return;
#endif
  if (A->DeviceLost != 0) {
    if (VpDeviceRebuild (A, "av1") == 0) {
      Test ("av1-context", 0, "the device was in error after an earlier group and could not be rebuilt (see the INFO lines "
                              "above)");
      return;
    }
  }
  if (Vpda1GroupBegin (A, &Ctx) == 0) {
    Test ("av1-context", 0, "the node 2 video context could not be created (set Parameters\\VideoAv1=1 and restart the GPU "
                            "device, keep HwSch=0; the ddi: create context line in the driver log names the reason)");
    return;
  }
#if VDVA1_SEGMENT_COUNT != 0
  for (I = 0u; I < VDVA1_SEGMENT_COUNT; I++) {
    Vpda1SegFromBuiltin (&Seg, &k_vdva1_segments[I]);
    Vpda1RunSeg (A, &Ctx, &Seg);
  }
#endif
  Vpda1GroupEnd (A, &Ctx);
}

/* ---- -av1fault 组 ---------------------------------------------------------------------------------------------- */

/* 一帧故障：按 Item 的替换地址或超时阈值提交，返回 1 = 提交成功、栅栏到点、并且判据符合
   这一项的期望。Case 是 VPA_FAULT_CASE_*；PfLine 非空时带出 AV1 页错误行（只有 badaddr 找这一行）。 */
static int
Vpda1FaultFrame (APP *A, VPDA1_DEC *D, const VPDA1_ITEM *Item, uint32_t Case, VPDA1_RESULT *Res,
                 char *PfLine, size_t PfCap, char *Verdict, size_t VerdictCap)
{
  const char *Hit = NULL;
  int         Ok;

  memset (Res, 0, sizeof (*Res));
  (void)Vpda1Frame (A, D, Item, Res);
  if (PfLine != NULL) {
    PfLine[0] = '\0';
  }
  /* 判定名与期望都是 vdecprobe_av1.h 的纯函数（VpaFaultVerdict、VpaFaultExpectOk），主机单测覆盖 */
  snprintf (Verdict, VerdictCap, "%s",
            VpaFaultVerdict ((Res->R.JobFound != 0) ? Res->R.JobVerdict : NULL, Res->R.Before.Av1Fail,
                             Res->R.After.Av1Fail, Res->R.Before.Av1Timeout, Res->R.After.Av1Timeout));

  if (Case == VPA_FAULT_CASE_BADADDR) {
    /* 提交侧检查先看：写表里的地址在影子页表里没有映射时，驱动在提交入口就拒绝（原因码 12），单元根本没读到那一页，
       页错误与复位都不会有，等 3 秒没有意义。这一种的判定名是 refused，期望与页错误、总线错误一视同仁
       （VpaFaultExpectOk） */
    if (LineFind (A, A->Step, "refused: ", "has no mapping in the process's", 1) != NULL) {
      snprintf (Verdict, VerdictCap, "refused");
    } else if (VpaFaultExpectOk (Case, Verdict, Res->R.After.Av1Last, 0) == 0) {
      /* 判定已经是总线错误时只找已有的页错误行、不再等：开发板上翻译不到的地址报成 swreg1 bit13，
         VSI 不报故障，等满 3 秒没有意义 */
      (void)VpWaitStepLine (A, "AV1 page fault", "pid ", 1, 3000u, &Hit);
    } else {
      Hit = LineFind (A, A->Step, "AV1 page fault", "pid ", 1);
    }
    if ((Hit != NULL) && (PfLine != NULL)) {
      snprintf (PfLine, PfCap, "%s", OneLine (Hit));
    }
  }
  Ok = (Res->R.SubmitOk != 0) && (Res->R.FenceOk != 0) &&
       VpaFaultExpectOk (Case, Verdict, Res->R.After.Av1Last, (Hit != NULL) ? 1 : 0);
  return Ok;
}

/* 两项故障：没有映射的输出地址与硬件超时。每一项之后等 AV1 的复位完成一行、重建设备与
   节点 2 的上下文，再解这一段的第一帧判通过。 */
static void
RunAv1FaultGroup (APP *A)
{
#if VDVA1_SEGMENT_COUNT == 0
  printf ("TEST av1_fault_badaddr SKIP  the AV1 vector header is empty: vdecvecgen -av1 has not been run\n");
  printf ("TEST av1_fault_hwtimeout SKIP  the AV1 vector header is empty: vdecvecgen -av1 has not been run\n");
  (void)A;
#else
  static const char *k_names[2] = { "av1_fault_badaddr", "av1_fault_hwtimeout" };
  VPDA1_CTX  Ctx;
  VPDA1_SEG  Seg;
  VPDA1_MAX  M;
  VPDA1_DEC  D;
  VPDA1_FIRST First;
  VPDA1_ITEM Item;
  VPDA1_RESULT Res;
  char       Why[640];
  char       PfLine[512];
  char       Verdict[64];
  uint64_t   Bad = 0u;
  uint32_t   BadFlags = 0u;
  uint32_t   BadLevels = 0u;
  int        BadOk;
  int        HaveD = 0;
  int        Ok;
  uint32_t   Case;

  memset (&D, 0, sizeof (D));
  if (A->DeviceLost != 0) {
    if (VpDeviceRebuild (A, "av1fault") == 0) {
      Test (k_names[0], 0, "the device was in error after an earlier group and could not be rebuilt (see the INFO lines "
                           "above)");
      Test (k_names[1], 0, "the device was in error after an earlier group and could not be rebuilt (see the INFO lines "
                           "above)");
      return;
    }
  }
  if (Vpda1GroupBegin (A, &Ctx) == 0) {
    Test (k_names[0], 0, "the node 2 video context could not be created (set Parameters\\VideoAv1=1 and restart the GPU "
                         "device, keep HwSch=0)");
    Test (k_names[1], 0, "the node 2 video context could not be created (set Parameters\\VideoAv1=1 and restart the GPU "
                         "device, keep HwSch=0)");
    return;
  }
  Vpda1SegFromBuiltin (&Seg, &k_vdva1_segments[0]);
  if (Vpda1MaxPass (&Seg, &M, Why, sizeof (Why)) == 0) {
    Info ("av1fault: %s", Why);
    Test (k_names[0], 0, Why);
    Test (k_names[1], 0, Why);
    Vpda1GroupEnd (A, &Ctx);
    return;
  }
  if (Vpda1DecInit (A, &D, &Seg, &M, Why, sizeof (Why)) == 0) {
    Info ("av1fault: %s", Why);
    Test (k_names[0], 0, Why);
    Test (k_names[1], 0, Why);
    Vpda1GroupEnd (A, &Ctx);
    return;
  }
  HaveD = 1;
  if (Vpda1FirstFrame (&Seg, &First, Why, sizeof (Why)) == 0) {
    Info ("av1fault: %s", Why);
    Test (k_names[0], 0, Why);
    Test (k_names[1], 0, Why);
    Vpda1DecDestroy (A, &D);
    Vpda1GroupEnd (A, &Ctx);
    return;
  }
  BadOk = VpFindUnmapped (A, D.MinAddress, &Bad, &BadFlags, &BadLevels);

  for (Case = 0u; Case < 2u; Case++) {
    char Detail[512];
    char Hex[VPA_MD5_HEX_BYTES];
    int  OutputOk = 0;
    int  ResetOk = 1;

    Why[0] = '\0';
    Detail[0] = '\0';
    Hex[0] = '\0';
    Ok = 1;
    memset (&Res, 0, sizeof (Res));
    Item = First.Item;
    if (Case == 0u) {
      if (BadOk == 0) {
        Ok = 0;
        snprintf (Why, sizeof (Why), "no unmapped address in the mapping range could be verified with 0xE02 PT_WALK");
      } else {
        Item.OutputAddr = Bad;
        if (Vpda1FaultFrame (A, &D, &Item, VPA_FAULT_CASE_BADADDR, &Res, PfLine, sizeof (PfLine), Verdict,
                             sizeof (Verdict)) == 0) {
          Ok = 0;
          snprintf (Why, sizeof (Why), "the frame at output address 0x%llX was judged neither a page fault nor a bus "
                    "error (swreg1 bit13) (submit nt=%s, fence %s, verdict \"%s\", av1 fail %u->%u, last=0x%08X)",
                    (unsigned long long)Bad,
                    NtStr (Res.R.SubmitNt), (Res.R.FenceOk != 0) ? "reached" : "not reached", Verdict,
                    Res.R.Before.Av1Fail, Res.R.After.Av1Fail, Res.R.After.Av1Last);
        }
        Info ("%s: output address 0x%llX; submit nt=%s; fence %llu %s after %lu ms; 0xE08 av1 fail %u->%u, timeout "
              "%u->%u, last=0x%08X%s", k_names[Case], (unsigned long long)Bad, NtStr (Res.R.SubmitNt),
              (unsigned long long)Res.R.FenceValue, (Res.R.FenceOk != 0) ? "reached" : "not reached",
              (unsigned long)Res.R.FenceMs, Res.R.Before.Av1Fail, Res.R.After.Av1Fail, Res.R.Before.Av1Timeout,
              Res.R.After.Av1Timeout, Res.R.After.Av1Last, (Res.R.E08Ok != 0) ? "" : " (0xE08 not read)");
        Info ("%s: the job was judged \"%s\"", k_names[Case], Verdict);
        if (strcmp (Verdict, "refused") == 0) {
          Info ("%s: the driver refused the submission at its submit check (reason 12, RKG_VID_REJ_IOVA_MAP): the "
                "address has no mapping in this process's page table, so the unit never read it", k_names[Case]);
        } else if (PfLine[0] != '\0') {
          Info ("%s: the driver logged: %s", k_names[Case], PfLine);
        } else {
          Info ("%s: no \"AV1 page fault ... pid ...\" line appeared%s", k_names[Case],
                ((Res.R.After.Av1Last & VPA_AV1_SW1_BUS_ERROR) != 0u)
                  ? "; swreg1 has bit13 (bus error): the unmapped address came back as an AHB exception"
                  : "");
        }
        if (Res.R.JobFound != 0) {
          Info ("%s: log: job done (%s) in %llu us", k_names[Case], Res.R.JobVerdict, Res.R.JobUs);
        }
      }
    } else {
      Item.TimeoutThreshold = 1u;
      if (Vpda1FaultFrame (A, &D, &Item, VPA_FAULT_CASE_HWTIMEOUT, &Res, NULL, 0u, Verdict, sizeof (Verdict)) == 0) {
        Ok = 0;
        snprintf (Why, sizeof (Why), "the job was judged \"%s\", want fail or timeout (submit nt=%s, fence %s, av1 fail "
                  "%u->%u, timeout %u->%u, last=0x%08X)", Verdict, NtStr (Res.R.SubmitNt),
                  (Res.R.FenceOk != 0) ? "reached" : "not reached", Res.R.Before.Av1Fail, Res.R.After.Av1Fail,
                  Res.R.Before.Av1Timeout, Res.R.After.Av1Timeout, Res.R.After.Av1Last);
      }
      Info ("%s: submit nt=%s; fence %llu %s after %lu ms; 0xE08 av1 fail %u->%u, timeout %u->%u, last=0x%08X%s",
            k_names[Case], NtStr (Res.R.SubmitNt), (unsigned long long)Res.R.FenceValue,
            (Res.R.FenceOk != 0) ? "reached" : "not reached", (unsigned long)Res.R.FenceMs, Res.R.Before.Av1Fail,
            Res.R.After.Av1Fail, Res.R.Before.Av1Timeout, Res.R.After.Av1Timeout, Res.R.After.Av1Last,
            (Res.R.E08Ok != 0) ? "" : " (0xE08 not read)");
      Info ("%s: the job was judged \"%s\"", k_names[Case], Verdict);
      if (Res.R.JobFound != 0) {
        Info ("%s: log: job done (%s) in %llu us", k_names[Case], Res.R.JobVerdict, Res.R.JobUs);
      }
    }
    if ((Res.R.SubmitOk != 0) && (strcmp (Verdict, "refused") != 0)) {
      /* 提交被拒绝的一笔没有在单元上执行过，驱动不会复位引擎，不必等复位完成一行 */
      ResetOk = Vpda1WaitResetDone (A, k_names[Case]);
      if (ResetOk == 0) {
        Ok = 0;
        strncat (Why, "; the AV1 reset did not finish after the failed frame", sizeof (Why) - strlen (Why) - 1u);
      }
    }
    Vpda1DecDestroy (A, &D);
    HaveD = 0;
    if (Vpda1Rebuild (A, &Ctx, k_names[Case]) == 0) {
      Ok = 0;
      strncat (Why, "; the device or the node 2 context could not be rebuilt", sizeof (Why) - strlen (Why) - 1u);
    } else if (Vpda1DecInit (A, &D, &Seg, &M, Why, sizeof (Why)) == 0) {
      Ok = 0;
      strncat (Why, "; the decode buffers could not be created on the new device", sizeof (Why) - strlen (Why) - 1u);
    } else {
      HaveD = 1;
      memset (&Res, 0, sizeof (Res));
      (void)Vpda1Frame (A, &D, &First.Item, &Res);
      if ((Res.R.BuildCode == 0u) && (Res.R.SurfaceIndexOk != 0)) {
        Vpda1OutputMd5 (&D, Res.R.SurfaceIndex, First.Item.Dx.Pic.width, First.Item.Dx.Pic.height, Hex);
        OutputOk = (strcmp (Hex, Seg.Md5[First.Item.DisplayIndex]) == 0) ? 1 : 0;
      }
      Res.R.OutputOk = OutputOk;
      if ((Res.R.SubmitOk != 0) && (Res.R.FenceOk != 0) && (Res.R.StateOk == 0)) {
        /* 重建后的一帧在单元上失败：驱动随即复位引擎 1。等复位完成一行再进下一项，否则下一项的提交
           落在复位期间，被驱动按"只报完成"受理而不执行（判定 skipped） */
        (void)Vpda1AfterDeviceFailure (A, k_names[Case]);
      }
      Info ("%s: the first frame after the rebuild: %s; entries=%u addresses=%u; fence %llu in %lu ms; state av1 fail "
            "%u->%u timeout %u->%u last=0x%08X; output md5 %s %s the expected %s", k_names[Case],
            ((Res.R.BuildCode == 0u) && (Res.EarlyWhy == NULL) && (Res.R.SubmitOk != 0) && (Res.R.FenceOk != 0) &&
             (Res.R.StateOk != 0) && (OutputOk != 0) && (Res.R.GuardOk != 0)) ? "passed" : "failed",
            Res.R.Entries, Res.R.AddrEntries, (unsigned long long)Res.R.FenceValue, (unsigned long)Res.R.FenceMs,
            Res.R.Before.Av1Fail, Res.R.After.Av1Fail, Res.R.Before.Av1Timeout, Res.R.After.Av1Timeout,
            Res.R.After.Av1Last, (Hex[0] != '\0') ? Hex : "(none)", (OutputOk != 0) ? "matches" : "differs from",
            Seg.Md5[First.Item.DisplayIndex]);
      if (Res.EarlyWhy != NULL) {
        Ok = 0;
        snprintf (Detail, sizeof (Detail), "the first frame after the rebuild: %s", Res.EarlyWhy);
      } else if (Res.R.BuildCode != 0u) {
        Ok = 0;
        snprintf (Detail, sizeof (Detail), "the first frame after the rebuild was refused: %s = %u (%s)",
                  (Res.R.Field != NULL) ? Res.R.Field : "?", Res.R.FieldValue,
                  vcodec_av1_build_reason_name (Res.R.BuildCode));
      } else if (Res.R.SubmitOk == 0) {
        Ok = 0;
        snprintf (Detail, sizeof (Detail), "the first frame after the rebuild: submit returned %s (entries %u, addresses "
                  "%u)", NtStr (Res.R.SubmitNt), Res.R.Entries, Res.R.AddrEntries);
      } else if (Res.R.FenceOk == 0) {
        Ok = 0;
        snprintf (Detail, sizeof (Detail), "the first frame after the rebuild: fence %llu not reached within %u ms "
                  "(signal nt=%s, wait after %lu ms)", (unsigned long long)Res.R.FenceValue, VPD_FRAME_MS,
                  NtStr (Res.R.SignalNt), (unsigned long)Res.R.FenceMs);
      } else if (Res.R.StateOk == 0) {
        Ok = 0;
        if (Res.R.E08Ok == 0) {
          snprintf (Detail, sizeof (Detail), "the first frame after the rebuild: Escape 0xE08 VIDEO_STATE is not readable "
                    "%s: nt=%s status=0x%08lX", (Res.R.E08Stage != NULL) ? Res.R.E08Stage : "", NtStr (Res.R.E08Nt),
                    (unsigned long)(ULONG)Res.R.E08Status);
        } else {
          snprintf (Detail, sizeof (Detail), "the first frame after the rebuild: state av1 fail %u->%u, timeout %u->%u, "
                    "last=0x%08X (want bit12 set and bits 13..18 clear)", Res.R.Before.Av1Fail, Res.R.After.Av1Fail,
                    Res.R.Before.Av1Timeout, Res.R.After.Av1Timeout, Res.R.After.Av1Last);
        }
      } else if (OutputOk == 0) {
        Ok = 0;
        if (Res.R.SurfaceIndexOk == 0) {
          snprintf (Detail, sizeof (Detail), "the first frame after the rebuild: CurrPicTextureIndex %u is outside the "
                    "surface pool", Res.R.SurfaceIndex);
        } else {
          snprintf (Detail, sizeof (Detail), "the first frame after the rebuild decoded to md5 %s, want %s", Hex,
                    Seg.Md5[First.Item.DisplayIndex]);
        }
      } else if (Res.R.GuardOk == 0) {
        Ok = 0;
        if (Res.R.GuardBlock != NULL) {
          if (Res.R.GuardIndex != 0xFFFFFFFFu) {
            snprintf (Detail, sizeof (Detail), "the first frame after the rebuild: the guard page of %s %u changed at byte "
                      "%u: read 0x%02X, want 0xA5 (GPU address 0x%llX)", Res.R.GuardBlock, Res.R.GuardIndex,
                      Res.R.GuardByte, (unsigned)Res.R.GuardValue, (unsigned long long)Res.R.GuardGpu);
          } else {
            snprintf (Detail, sizeof (Detail), "the first frame after the rebuild: the guard page of %s changed at byte "
                      "%u: read 0x%02X, want 0xA5 (GPU address 0x%llX)", Res.R.GuardBlock, Res.R.GuardByte,
                      (unsigned)Res.R.GuardValue, (unsigned long long)Res.R.GuardGpu);
          }
        } else {
          snprintf (Detail, sizeof (Detail), "the first frame after the rebuild: a guard page changed, but the failing "
                    "block was not recorded");
        }
      }
      if (Detail[0] != '\0') {
        strncat (Why, "; ", sizeof (Why) - strlen (Why) - 1u);
        strncat (Why, Detail, sizeof (Why) - strlen (Why) - 1u);
      }
    }
    Test (k_names[Case], Ok, Why);
    if (Ok != 0) {
      Info ("%s: the process is still running; the first frame decoded after the rebuild matched md5 %s", k_names[Case],
            Hex);
    }
    if (HaveD == 0) {
      Test (k_names[1 - Case], 0, "the device, the node 2 context or the decode buffers are not available after the "
                                  "first fault");
      break;
    }
  }
  if (HaveD != 0) {
    Vpda1DecDestroy (A, &D);
  }
  Vpda1GroupEnd (A, &Ctx);
#endif
}

/* ---- -dump 的 AV1 部分 ----------------------------------------------------------------------------------------- */

/* 一段的假地址与布局。码流、解码器级块、每作业块各一段，十块内部参考表面与十块后处理器
   输出各一段；地址从 VP_DUMP_BASE 起，每块按 4 KiB 对齐。 */
typedef struct {
  uint64_t            StreamGpu;
  uint64_t            DecGpu;
  uint64_t            JobGpu;
  uint64_t            CdfInGpu;
  uint64_t            CdfOutGpu;
  uint64_t            LumaGpu[VPDA1_SURFACE_POOL];
  uint64_t            ChromaGpu[VPDA1_SURFACE_POOL];
  uint64_t            MvGpu[VPDA1_SURFACE_POOL];
  uint64_t            OutputGpu[VPDA1_SURFACE_POOL];
  VCODEC_AV1_LAYOUT   Layout;
  uint32_t            Width;
  uint32_t            Height;
  uint32_t            BitDepth;
  uint32_t            MaxTileCols;
  uint32_t            MaxStream;
  uint32_t            Stride;
  uint32_t            HeightAligned;
} VPDA1_DUMP;

/* 一个提交帧在数据文件里的内容：DXVA 两结构、这一帧的 tile 数据、CDF 输入表、整张写表
   与库的出参。show_existing_frame 的帧不提交，不进这些数组。 */
typedef struct {
  DXVA_PicParams_AV1   Pic;
  DXVA_Tile_AV1        Tiles[VCODEC_AV1_MAX_TILES];
  uint32_t             TileCount;
  const uint8_t       *Stream;
  uint32_t             Bytes;
  uint8_t              CdfIn[VCODEC_AV1_CDF_TABLE_SIZE];
  uint8_t              Table[RKG_VID_SUB_PRIV_SIZE];
  VCODEC_AV1_BUILD_OUT Out;
  uint32_t             Index;
} VPDA1_DUMP_FRAME;

/* 按这一段的最大尺寸、位深、tile 列数与最长一帧算布局并分配假地址。返回 1 = 成功。 */
static inline int
Vpda1DumpBlocks (const VPDA1_SEG *S, const VPDA1_MAX *M, VPDA1_DUMP *B, char *Why, size_t Cap)
{
  VCODEC_LAYOUT_ERROR Le;
  uint64_t            Cursor = VP_DUMP_BASE;
  uint32_t            Format;
  uint32_t            I;

  memset (B, 0, sizeof (*B));
  B->Width = M->MaxWidth;
  B->Height = M->MaxHeight;
  B->BitDepth = M->BitDepth;
  B->MaxTileCols = M->MaxTileCols;
  B->MaxStream = M->MaxStream;
  B->Stride = (M->BitDepth == VCODEC_AV1_BIT_DEPTH_10) ? (((M->MaxWidth * 2u) + 15u) & ~15u)
                                                       : ((M->MaxWidth + 15u) & ~15u);
  B->HeightAligned = (M->MaxHeight + 7u) & ~7u;
  Format = (M->BitDepth == VCODEC_AV1_BIT_DEPTH_10) ? VCODEC_AV1_PP_FORMAT_P010
                                                    : VCODEC_AV1_PP_FORMAT_NV12;
  if (vcodec_av1_layout (B->Width, B->Height, B->BitDepth, B->MaxTileCols, Format, B->Stride,
                         B->HeightAligned, B->MaxStream, &B->Layout, &Le) != VCODEC_AV1_LAYOUT_OK) {
    snprintf (Why, Cap, "the library refused the buffer layout: %s = %u (%s)",
              (Le.Field != NULL) ? Le.Field : "?", Le.Value, vcodec_av1_layout_reason_name (Le.Code));
    return 0;
  }
  B->StreamGpu = Cursor;
  Cursor += VpAlignUp (B->Layout.StreamSize, VPD_PAGE_BYTES);
  B->DecGpu = Cursor;
  Cursor += VpAlignUp (B->Layout.Dec.Size, VPD_PAGE_BYTES);
  B->JobGpu = Cursor;
  Cursor += VpAlignUp (B->Layout.Job.Size, VPD_PAGE_BYTES);
  B->CdfInGpu = B->JobGpu + B->Layout.Job.CdfIn.Offset;
  B->CdfOutGpu = B->JobGpu + B->Layout.Job.CdfOut.Offset;
  for (I = 0u; I < VPDA1_SURFACE_POOL; I++) {
    B->LumaGpu[I] = Cursor;
    B->ChromaGpu[I] = Cursor + B->Layout.Ref.ChromaOffset;
    B->MvGpu[I] = Cursor + B->Layout.Ref.MvOffset;
    Cursor += VpAlignUp (B->Layout.Ref.Size, VPD_PAGE_BYTES);
  }
  for (I = 0u; I < VPDA1_SURFACE_POOL; I++) {
    B->OutputGpu[I] = Cursor;
    Cursor += VpAlignUp (B->Layout.Pp.Size, VPD_PAGE_BYTES);
  }
  if (Cursor >= VPD_TOP_ADDRESS) {
    snprintf (Why, Cap, "the fake addresses run past 0xFFE00000");
    return 0;
  }
  (void)S;
  return 1;
}

/* 段名转 C 标识符：'-' 换 '_'，其余原样（段名只有小写字母、数字与 '-'）。 */
static inline void
Vpda1DumpCTag (const char *Name, char *Out, size_t Cap)
{
  size_t I;

  for (I = 0u; (I + 1u < Cap) && (Name[I] != '\0'); I++) {
    Out[I] = (Name[I] == '-') ? '_' : Name[I];
  }
  Out[I] = '\0';
}

/* 把这一段的地址、各块大小与每个提交帧的 DXVA、tile 表、CDF 输入表、写表与出参写成
   C 数组。数组以段名加前缀命名，字节按每行 16 个写出；测试按 sizeof 重组成结构。 */
static inline void
Vpda1DumpWriteC (FILE *C, const VPDA1_SEG *S, const VPDA1_DUMP *B, const VPDA1_DUMP_FRAME *Fr,
                 uint32_t FrameCount, uint32_t ItemCount, const uint32_t *Submit, const uint32_t *Surface)
{
  char     CTag[64];
  uint32_t MaxTiles = 1u;
  uint32_t I;
  uint32_t J;

  Vpda1DumpCTag (S->Name, CTag, sizeof (CTag));
  for (I = 0u; I < FrameCount; I++) {
    if (Fr[I].TileCount > MaxTiles) {
      MaxTiles = Fr[I].TileCount;
    }
  }
  fprintf (C, "\n/* %s：%ux%u，位深 %u，tile 列数 %u，%u 个提交帧、%u 项；地址从 0x%llX 起；每帧的码流长度见 "
              "stream_bytes。 */\n", S->Name, B->Width, B->Height, B->BitDepth, B->MaxTileCols, FrameCount,
           ItemCount, (unsigned long long)VP_DUMP_BASE);
  fprintf (C, "static const uint32_t k_dump_%s_stream_gpu = 0x%08Xu;\n", CTag, (unsigned)B->StreamGpu);
  fprintf (C, "static const uint32_t k_dump_%s_dec_gpu = 0x%08Xu;\n", CTag, (unsigned)B->DecGpu);
  fprintf (C, "static const uint32_t k_dump_%s_job_gpu = 0x%08Xu;\n", CTag, (unsigned)B->JobGpu);
  fprintf (C, "static const uint32_t k_dump_%s_cdf_in_gpu = 0x%08Xu;\n", CTag, (unsigned)B->CdfInGpu);
  fprintf (C, "static const uint32_t k_dump_%s_cdf_out_gpu = 0x%08Xu;\n", CTag, (unsigned)B->CdfOutGpu);
  fprintf (C, "static const uint32_t k_dump_%s_stride = %uu;\n", CTag, B->Stride);
  fprintf (C, "static const uint32_t k_dump_%s_height_aligned = %uu;\n", CTag, B->HeightAligned);
  fprintf (C, "static const uint32_t k_dump_%s_bit_depth = %uu;\n", CTag, B->BitDepth);
  fprintf (C, "static const uint32_t k_dump_%s_width = %uu;\n", CTag, B->Width);
  fprintf (C, "static const uint32_t k_dump_%s_height = %uu;\n", CTag, B->Height);
  fprintf (C, "static const uint32_t k_dump_%s_tile_cols = %uu;\n", CTag, B->MaxTileCols);
  fprintf (C, "static const uint32_t k_dump_%s_surface_count = %uu;\n", CTag, (unsigned)VPDA1_SURFACE_POOL);
  fprintf (C, "static const uint32_t k_dump_%s_luma_gpu[%uu] = {", CTag, (unsigned)VPDA1_SURFACE_POOL);
  for (I = 0u; I < VPDA1_SURFACE_POOL; I++) {
    fprintf (C, " 0x%08Xu%s", (unsigned)B->LumaGpu[I], (I + 1u == VPDA1_SURFACE_POOL) ? "" : ",");
  }
  fprintf (C, " };\n");
  fprintf (C, "static const uint32_t k_dump_%s_chroma_gpu[%uu] = {", CTag, (unsigned)VPDA1_SURFACE_POOL);
  for (I = 0u; I < VPDA1_SURFACE_POOL; I++) {
    fprintf (C, " 0x%08Xu%s", (unsigned)B->ChromaGpu[I], (I + 1u == VPDA1_SURFACE_POOL) ? "" : ",");
  }
  fprintf (C, " };\n");
  fprintf (C, "static const uint32_t k_dump_%s_mv_gpu[%uu] = {", CTag, (unsigned)VPDA1_SURFACE_POOL);
  for (I = 0u; I < VPDA1_SURFACE_POOL; I++) {
    fprintf (C, " 0x%08Xu%s", (unsigned)B->MvGpu[I], (I + 1u == VPDA1_SURFACE_POOL) ? "" : ",");
  }
  fprintf (C, " };\n");
  fprintf (C, "static const uint32_t k_dump_%s_output_gpu[%uu] = {", CTag, (unsigned)VPDA1_SURFACE_POOL);
  for (I = 0u; I < VPDA1_SURFACE_POOL; I++) {
    fprintf (C, " 0x%08Xu%s", (unsigned)B->OutputGpu[I], (I + 1u == VPDA1_SURFACE_POOL) ? "" : ",");
  }
  fprintf (C, " };\n");
  fprintf (C, "static const uint32_t k_dump_%s_stream_size = %uu;\n", CTag, (unsigned)B->Layout.StreamSize);
  fprintf (C, "static const uint32_t k_dump_%s_dec_size = %uu;\n", CTag, (unsigned)B->Layout.Dec.Size);
  fprintf (C, "static const uint32_t k_dump_%s_job_size = %uu;\n", CTag, (unsigned)B->Layout.Job.Size);
  fprintf (C, "static const uint32_t k_dump_%s_ref_size = %uu;\n", CTag, (unsigned)B->Layout.Ref.Size);
  fprintf (C, "static const uint32_t k_dump_%s_pp_size = %uu;\n", CTag, (unsigned)B->Layout.Pp.Size);
  fprintf (C, "static const uint32_t k_dump_%s_ref_chroma_offset = %uu;\n", CTag,
           (unsigned)B->Layout.Ref.ChromaOffset);
  fprintf (C, "static const uint32_t k_dump_%s_ref_mv_offset = %uu;\n", CTag, (unsigned)B->Layout.Ref.MvOffset);
  fprintf (C, "static const uint32_t k_dump_%s_pp_chroma_offset = %uu;\n", CTag,
           (unsigned)B->Layout.Pp.ChromaOffset);

  fprintf (C, "\nstatic const uint32_t k_dump_%s_item_count = %uu;\n", CTag, ItemCount);
  fprintf (C, "static const uint32_t k_dump_%s_submit[] = {", CTag);
  for (I = 0u; I < ItemCount; I++) {
    fprintf (C, " %uu%s", Submit[I], (I + 1u == ItemCount) ? "" : ",");
  }
  fprintf (C, " };\n");
  fprintf (C, "static const uint32_t k_dump_%s_surface[] = {", CTag);
  for (I = 0u; I < ItemCount; I++) {
    fprintf (C, " %uu%s", Surface[I], (I + 1u == ItemCount) ? "" : ",");
  }
  fprintf (C, " };\n");

  fprintf (C, "static const uint32_t k_dump_%s_stream_bytes[] = {", CTag);
  for (I = 0u; I < FrameCount; I++) {
    fprintf (C, " %uu%s", Fr[I].Bytes, (I + 1u == FrameCount) ? "" : ",");
  }
  fprintf (C, " };\n");
  fprintf (C, "\nstatic const uint32_t k_dump_%s_stream_off[] = {", CTag);
  {
    uint32_t Off = 0u;

    for (I = 0u; I <= FrameCount; I++) {
      fprintf (C, " %uu%s", Off, (I == FrameCount) ? " };\n" : ",");
      if (I < FrameCount) {
        Off += Fr[I].Bytes;
      }
    }
  }
  fprintf (C, "\nstatic const uint8_t k_dump_%s_stream_data[] = {\n", CTag);
  for (I = 0u; I < FrameCount; I++) {
    fprintf (C, "  /* frame %u */\n", Fr[I].Index);
    VpCBytes (C, Fr[I].Stream, Fr[I].Bytes, "  ");
    if (I + 1u < FrameCount) {
      fprintf (C, "  ,\n");
    }
  }
  fprintf (C, "};\n");

  fprintf (C, "\nstatic const uint8_t k_dump_%s_pic[][sizeof (DXVA_PicParams_AV1)] = {\n", CTag);
  for (I = 0u; I < FrameCount; I++) {
    fprintf (C, "  { /* frame %u */\n", Fr[I].Index);
    VpCBytes (C, (const uint8_t *)&Fr[I].Pic, sizeof (Fr[I].Pic), "    ");
    fprintf (C, "  },\n");
  }
  fprintf (C, "};\n");

  fprintf (C, "static const uint32_t k_dump_%s_tile_count[] = {", CTag);
  for (I = 0u; I < FrameCount; I++) {
    fprintf (C, " %uu%s", Fr[I].TileCount, (I + 1u == FrameCount) ? "" : ",");
  }
  fprintf (C, " };\n");
  fprintf (C, "\nstatic const uint8_t k_dump_%s_tiles[][%u][sizeof (DXVA_Tile_AV1)] = {\n", CTag, MaxTiles);
  for (I = 0u; I < FrameCount; I++) {
    fprintf (C, "  { /* frame %u */\n", Fr[I].Index);
    for (J = 0u; J < Fr[I].TileCount; J++) {
      fprintf (C, "    { /* tile %u */\n", J);
      VpCBytes (C, (const uint8_t *)&Fr[I].Tiles[J], sizeof (Fr[I].Tiles[J]), "      ");
      fprintf (C, "    },\n");
    }
    fprintf (C, "  },\n");
  }
  fprintf (C, "};\n");

  fprintf (C, "\nstatic const uint8_t k_dump_%s_cdf_in[][VCODEC_AV1_CDF_TABLE_SIZE] = {\n", CTag);
  for (I = 0u; I < FrameCount; I++) {
    fprintf (C, "  { /* frame %u */\n", Fr[I].Index);
    VpCBytes (C, Fr[I].CdfIn, VCODEC_AV1_CDF_TABLE_SIZE, "    ");
    fprintf (C, "  },\n");
  }
  fprintf (C, "};\n");

  fprintf (C, "\nstatic const uint8_t k_dump_%s_table[][RKG_VID_SUB_PRIV_SIZE] = {\n", CTag);
  for (I = 0u; I < FrameCount; I++) {
    fprintf (C, "  { /* frame %u */\n", Fr[I].Index);
    VpCBytes (C, Fr[I].Table, RKG_VID_SUB_PRIV_SIZE, "    ");
    fprintf (C, "  },\n");
  }
  fprintf (C, "};\n");

  fprintf (C, "\nstatic const uint32_t k_dump_%s_out_primary_ref[] = {", CTag);
  for (I = 0u; I < FrameCount; I++) {
    fprintf (C, " %uu%s", Fr[I].Out.PrimaryRefTexture, (I + 1u == FrameCount) ? "" : ",");
  }
  fprintf (C, " };\n");
  fprintf (C, "static const uint32_t k_dump_%s_out_default_cdf[] = {", CTag);
  for (I = 0u; I < FrameCount; I++) {
    fprintf (C, " %uu%s", Fr[I].Out.DefaultCdf, (I + 1u == FrameCount) ? "" : ",");
  }
  fprintf (C, " };\n");
  fprintf (C, "static const uint32_t k_dump_%s_out_missing_refs[] = {", CTag);
  for (I = 0u; I < FrameCount; I++) {
    fprintf (C, " 0x%Xu%s", Fr[I].Out.MissingRefs, (I + 1u == FrameCount) ? "" : ",");
  }
  fprintf (C, " };\n");
  fprintf (C, "static const uint32_t k_dump_%s_out_tile_count[] = {", CTag);
  for (I = 0u; I < FrameCount; I++) {
    fprintf (C, " %uu%s", Fr[I].Out.TileCount, (I + 1u == FrameCount) ? "" : ",");
  }
  fprintf (C, " };\n");
  fprintf (C, "static const uint32_t k_dump_%s_out_tile_size_bytes[] = {", CTag);
  for (I = 0u; I < FrameCount; I++) {
    fprintf (C, " %uu%s", Fr[I].Out.TileSizeBytes, (I + 1u == FrameCount) ? "" : ",");
  }
  fprintf (C, " };\n");
  fprintf (C, "static const uint32_t k_dump_%s_out_apply_grain[] = {", CTag);
  for (I = 0u; I < FrameCount; I++) {
    fprintf (C, " %uu%s", Fr[I].Out.ApplyGrain, (I + 1u == FrameCount) ? "" : ",");
  }
  fprintf (C, " };\n");
}

/* -dump -c 的 AV1 数据文件路径：与 -c 给的 H.264 数据文件同目录，固定名
   vcodec_av1_vectors_data.h。-c 没给目录成分时落在当前目录。 */
static inline void
Vpda1DumpDataPath (const char *DumpFile, char *Out, size_t Cap)
{
  const char *Slash = NULL;
  const char *P;
  size_t      I;

  for (P = DumpFile; *P != '\0'; P++) {
    if ((*P == '\\') || (*P == '/')) {
      Slash = P;
    }
  }
  I = 0u;
  if ((Slash != NULL) && (Slash != DumpFile)) {
    I = (size_t)(Slash - DumpFile) + 1u;
  }
  snprintf (Out, Cap, "%.*svcodec_av1_vectors_data.h", (int)I, DumpFile);
}

/* -dump 的一段：假地址上逐帧调库出写表，打印每帧的 DXVA、tile 表、出参与写表；C 非 NULL
   时把这一段的输入与库的输出存进数据文件。不建设备、不提交。返回 1 = 全部成功。
   一段的项（提交帧与 show_existing）上限：八段内置向量最多 14 项，取 256 留余量。 */
#define VPDA1_DUMP_ITEMS 256u

typedef struct {
  const VPDA1_SEG    *S;
  const VPDA1_DUMP   *B;
  VCODEC_AV1_SURFACE *Surfaces;
  uint8_t            *StreamCpu;
  uint8_t            *DecCpu;
  uint8_t            *JobCpu;
  VPDA1_DUMP_FRAME   *Fr;
  uint32_t            FrameCount;
  uint32_t            ItemCount;
  uint32_t            Submit[VPDA1_DUMP_ITEMS];
  uint32_t            Surface[VPDA1_DUMP_ITEMS];
  int                 Ok;
  int                 Mem;                     /* -mem：另写块图与四张私有表 */
} VPDA1_DUMP_RUN;

/* 一帧的 DUMP 行：DXVA 的关键字段、参考表、tile 表、库的出参与写表。 */
static void
Vpda1DumpPrint (const VPDA1_DUMP_RUN *Run, const VPDA1_ITEM *Item, const DXVA_PicParams_AV1 *Pic,
                const RKG_VID_SUB_PRIV *Sp, const VCODEC_AV1_BUILD_OUT *Bo, uint32_t AddrCount)
{
  const VPDA1_DUMP *B = Run->B;
  const char       *Name = Run->S->Name;
  uint32_t          I;

  printf ("DUMP %s frame %u: %ux%u (max %ux%u), bit depth %u, profile %u, frame_type %u, show=%u, primary_ref=%u, "
          "order_hint=%u/%u, reference_frame_update=%u; tiles %ux%u context_update=%u\n", Name, (unsigned)Item->Index,
          (unsigned)Pic->width, (unsigned)Pic->height, (unsigned)B->Width, (unsigned)B->Height,
          (unsigned)Pic->bitdepth, (unsigned)Pic->seq_profile, (unsigned)Pic->format.frame_type,
          (unsigned)Pic->format.show_frame, (unsigned)Pic->primary_ref_frame, (unsigned)Pic->order_hint,
          (unsigned)Pic->order_hint_bits, (unsigned)Pic->coding.reference_frame_update,
          (unsigned)Pic->tiles.cols, (unsigned)Pic->tiles.rows, (unsigned)Pic->tiles.context_update_id);
  printf ("DUMP %s frame %u: coding=0x%08X: cdef=%u restoration=%u film_grain=%u intrabc=%u skip_mode=%u "
          "use_ref_frame_mvs=%u disable_cdf_update=%u disable_frame_end_update_cdf=%u tx_mode=%u reference_mode=%u "
          "high_precision_mv=%u\n", Name, (unsigned)Item->Index, (unsigned)Pic->coding.CodingParamToolFlags,
          (unsigned)Pic->coding.cdef, (unsigned)Pic->coding.restoration, (unsigned)Pic->coding.film_grain,
          (unsigned)Pic->coding.intrabc, (unsigned)Pic->coding.skip_mode, (unsigned)Pic->coding.use_ref_frame_mvs,
          (unsigned)Pic->coding.disable_cdf_update, (unsigned)Pic->coding.disable_frame_end_update_cdf,
          (unsigned)Pic->coding.tx_mode, (unsigned)Pic->coding.reference_mode,
          (unsigned)Pic->coding.high_precision_mv);
  printf ("DUMP %s frame %u: qindex=%u dc y/u/v=%d/%d/%d ac u/v=%d/%d; qm y/u/v=%u/%u/%u; lf y=%u/%u u=%u v=%u "
          "sharpness=%u; cdef damping=%u bits=%u; lr %u/%u/%u\n", Name, (unsigned)Item->Index,
          (unsigned)Pic->quantization.base_qindex, (int)Pic->quantization.y_dc_delta_q,
          (int)Pic->quantization.u_dc_delta_q, (int)Pic->quantization.v_dc_delta_q,
          (int)Pic->quantization.u_ac_delta_q, (int)Pic->quantization.v_ac_delta_q,
          (unsigned)Pic->quantization.qm_y, (unsigned)Pic->quantization.qm_u, (unsigned)Pic->quantization.qm_v,
          (unsigned)Pic->loop_filter.filter_level[0], (unsigned)Pic->loop_filter.filter_level[1],
          (unsigned)Pic->loop_filter.filter_level_u, (unsigned)Pic->loop_filter.filter_level_v,
          (unsigned)Pic->loop_filter.sharpness_level, (unsigned)Pic->cdef.damping, (unsigned)Pic->cdef.bits,
          (unsigned)Pic->loop_filter.frame_restoration_type[0],
          (unsigned)Pic->loop_filter.frame_restoration_type[1],
          (unsigned)Pic->loop_filter.frame_restoration_type[2]);
  for (I = 0u; I < VCODEC_AV1_REFS_PER_FRAME; I++) {
    uint32_t Slot = (uint32_t)Pic->frame_refs[I].Index;

    if (Slot >= VCODEC_AV1_NUM_REF_FRAMES) {
      continue;
    }
    printf ("DUMP %s frame %u: ref[%u] slot=%u tex=%u\n", Name, (unsigned)Item->Index, (unsigned)I,
            (unsigned)Slot, (unsigned)Pic->RefFrameMapTextureIndex[Slot]);
  }
  for (I = 0u; I < Item->Dx.TileCount; I++) {
    printf ("DUMP %s frame %u: tile[%u] offset=%u bytes=%u row=%u col=%u anchor=%u\n", Name,
            (unsigned)Item->Index, (unsigned)I, (unsigned)Item->Dx.Tile[I].DataOffset,
            (unsigned)Item->Dx.Tile[I].DataSize, (unsigned)Item->Dx.Tile[I].row,
            (unsigned)Item->Dx.Tile[I].column, (unsigned)Item->Dx.Tile[I].anchor_frame);
  }
  printf ("DUMP %s frame %u: entries=%u addresses=%u; primary_ref=%u default_cdf=%u missing_refs=0x%04X tiles=%u "
          "tile_size_bytes=%u grain=%u\n", Name, (unsigned)Item->Index, (unsigned)Sp->Count, AddrCount,
          (unsigned)Bo->PrimaryRefTexture, (unsigned)Bo->DefaultCdf, (unsigned)Bo->MissingRefs,
          (unsigned)Bo->TileCount, (unsigned)Bo->TileSizeBytes, (unsigned)Bo->ApplyGrain);
  for (I = 0u; I < Sp->Count; I++) {
    printf ("DUMP %s frame %u: entry %u reg=0x%03X flags=0x%04X value=0x%08X\n", Name,
            (unsigned)Item->Index, (unsigned)I, (unsigned)Sp->Entry[I].Reg, (unsigned)Sp->Entry[I].Flags,
            (unsigned)Sp->Entry[I].Value);
  }
}

static int
Vpda1DumpVisit (void *Ctx, const VPDA1_ITEM *Item, char *Why, size_t Cap)
{
  VPDA1_DUMP_RUN                *Run = (VPDA1_DUMP_RUN *)Ctx;
  const VPDA1_DUMP              *B = Run->B;
  VCODEC_AV1_BUILD_IN            Bi;
  VCODEC_AV1_BUILD_OUT           Bo;
  VCODEC_AV1_FRAME               Frame;
  VCODEC_LAYOUT_ERROR            Le;
  VCODEC_AV1_ERROR               Be;
  RKG_VID_SUB_PRIV               Sp;
  DXVA_PicParams_AV1             Pic;
  const uint8_t                 *SrcCdf;
  uint8_t                       *CdfIn = Run->JobCpu + B->Layout.Job.CdfIn.Offset;
  uint8_t                       *CdfOut = Run->JobCpu + B->Layout.Job.CdfOut.Offset;
  uint32_t                       Curr;
  uint32_t                       AddrCount;
  uint32_t                       I;
  uint32_t                       Ret;
  char                           T[160];

  snprintf (T, sizeof (T), "dump-%s-%u", Run->S->Name, (unsigned)Item->Index);
  if (Run->ItemCount >= VPDA1_DUMP_ITEMS) {
    Test (T, 0, "the segment has more items than the dump holds");
    Run->Ok = 0;
    return 0;
  }
  if (Item->Dx.Submit == 0u) {
    Run->Submit[Run->ItemCount] = 0u;
    Run->Surface[Run->ItemCount] = Item->Dx.Surface;
    Run->ItemCount++;
    printf ("DUMP %s frame %u: show_existing_frame surface[%u]; not submitted\n", Run->S->Name,
            (unsigned)Item->Index, (unsigned)Item->Dx.Surface);
    return 1;
  }
  memcpy (&Pic, &Item->Dx.Pic, sizeof (Pic));
  Curr = (uint32_t)Pic.CurrPicTextureIndex;
  Run->Submit[Run->ItemCount] = 1u;
  Run->Surface[Run->ItemCount] = Curr;
  Run->ItemCount++;
  if (Curr >= VPDA1_SURFACE_POOL) {
    snprintf (Why, Cap, "CurrPicTextureIndex %u is outside 0..%u", Curr, (unsigned)(VPDA1_SURFACE_POOL - 1u));
    Test (T, 0, Why);
    Run->Ok = 0;
    return 1;
  }
  if ((Item->StreamBytes == 0u) || ((uint64_t)Item->StreamBytes > B->Layout.StreamSize)) {
    snprintf (Why, Cap, "the frame has %u byte(s), the stream block holds %llu", (unsigned)Item->StreamBytes,
              (unsigned long long)B->Layout.StreamSize);
    Test (T, 0, Why);
    Run->Ok = 0;
    return 1;
  }
  memset (Run->StreamCpu, 0, (size_t)B->Layout.StreamSize);
  memcpy (Run->StreamCpu, Item->Stream, Item->StreamBytes);
  memset (Run->DecCpu, 0, (size_t)B->Layout.Dec.Size);
  memset (Run->JobCpu, 0, (size_t)B->Layout.Job.Size);

  SrcCdf = Vpda1CdfSource (&Pic, Run->Surfaces);
  vcodec_av1_cdf_prepare (&Pic, SrcCdf, CdfIn);

  memset (&Bi, 0, sizeof (Bi));
  Bi.Pp = &Pic;
  Bi.Tiles = Item->Dx.Tile;
  Bi.TileCount = Item->Dx.TileCount;
  Bi.StreamGpu = (uint32_t)B->StreamGpu;
  Bi.StreamCpu = Run->StreamCpu;
  Bi.StreamLength = Item->StreamBytes;
  Bi.StreamCapacity = (uint32_t)B->Layout.StreamSize;
  Bi.Surfaces = Run->Surfaces;
  Bi.OutputAddr = B->OutputGpu[Curr];
  Bi.OutputStride = B->Stride;
  Bi.OutputHeightAligned = B->HeightAligned;
  Bi.OutputFormat = (B->BitDepth == VCODEC_AV1_BIT_DEPTH_10) ? VCODEC_AV1_PP_FORMAT_P010
                                                             : VCODEC_AV1_PP_FORMAT_NV12;
  Bi.DecGpu = B->DecGpu;
  Bi.DecCpu = Run->DecCpu;
  Bi.CdfInGpu = B->CdfInGpu;
  Bi.CdfOutGpu = B->CdfOutGpu;
  Bi.Priv = &Sp;
  Bi.ResvStart = VP_DUMP_RESV_START;
  Bi.ResvSize = VP_DUMP_RESV_SIZE;
  Bi.TimeoutThreshold = 0u;
  /* 与 Vpda1Frame 相同：传入建块时的解码器级布局。 */
  Bi.DecoderLayout = &B->Layout;
  memset (&Bo, 0, sizeof (Bo));
  Ret = vcodec_av1_build_ex (&Bi, &Bo, &Be);
  if (Ret != VCODEC_AV1_BUILD_OK) {
    if (Ret == VCODEC_AV1_BUILD_REJ_WTAB) {
      snprintf (Why, Cap, "library refused %s = %u (%s) reg 0x%03X check %s", (Be.Field != NULL) ? Be.Field : "?",
                Be.Value, vcodec_av1_build_reason_name (Ret), (unsigned)Be.Reg, vcodec_wtab_reason_name (Be.SubCode));
    } else {
      snprintf (Why, Cap, "library refused %s = %u (%s)", (Be.Field != NULL) ? Be.Field : "?", Be.Value,
                vcodec_av1_build_reason_name (Ret));
    }
    Test (T, 0, Why);
    Run->Ok = 0;
    return 1;
  }
  AddrCount = 0u;
  for (I = 0u; I < Sp.Count; I++) {
    if ((Sp.Entry[I].Flags & RKG_VID_REG_F_IOVA) != 0u) {
      AddrCount++;
    }
  }
  memset (&Frame, 0, sizeof (Frame));
  if (vcodec_av1_state_derive (&Pic, Run->Surfaces, &Frame, &Le) != VCODEC_AV1_STATE_OK) {
    snprintf (Why, Cap, "vcodec_av1_state_derive refused %s = %u", (Le.Field != NULL) ? Le.Field : "?", Le.Value);
    Test (T, 0, Why);
    Run->Ok = 0;
    return 1;
  }
  /* 这里不解码：CDF 输出表按输入表原样填（相当于硬件没有更新 CDF），再按 finish 的规则
     写回本帧表面的副本。帧间帧因此拿到 primary ref 那一帧的副本，与板上同一条路径。 */
  memcpy (CdfOut, CdfIn, VCODEC_AV1_CDF_TABLE_SIZE);
  vcodec_av1_cdf_finish (&Pic, SrcCdf, CdfOut, Run->Surfaces[Curr].Cdf);
  vcodec_av1_surface_commit (&Pic, Run->Surfaces, &Frame, Run->Surfaces[Curr].LumaAddr,
                             Run->Surfaces[Curr].ChromaAddr, Run->Surfaces[Curr].MvAddr,
                             Run->Surfaces[Curr].Cdf);

  Vpda1DumpPrint (Run, Item, &Pic, &Sp, &Bo, AddrCount);
  if (Run->Mem != 0) {
    /* 四张私有表各在自己的块内偏移处；地址寄存器取值非 0 的那张才写。 */
    uint32_t Value;

    Value = VpMemRegValue (&Sp, VDPU981_ADDR_CDF_IN_LO);
    if (Value != 0u) {
      VpMemTable (Run->S->Name, (uint32_t)Item->Index, "cdf", VDPU981_ADDR_CDF_IN_LO, Value - B->JobGpu,
                  Run->JobCpu + B->Layout.Job.CdfIn.Offset, VCODEC_AV1_CDF_TABLE_SIZE);
    }
    Value = VpMemRegValue (&Sp, VDPU981_ADDR_GRAIN_LO);
    if (Value != 0u) {
      VpMemTable (Run->S->Name, (uint32_t)Item->Index, "film-grain", VDPU981_ADDR_GRAIN_LO, Value - B->DecGpu,
                  Run->DecCpu + B->Layout.Dec.FilmGrain.Offset, VCODEC_AV1_FG_DATA_SIZE);
    }
    Value = VpMemRegValue (&Sp, VDPU981_ADDR_GLOBAL_MODEL_LO);
    if (Value != 0u) {
      VpMemTable (Run->S->Name, (uint32_t)Item->Index, "global-model", VDPU981_ADDR_GLOBAL_MODEL_LO,
                  Value - B->DecGpu, Run->DecCpu + B->Layout.Dec.GlobalModel.Offset,
                  7u * VCODEC_AV1_GM_ENTRY_SIZE);
    }
    Value = VpMemRegValue (&Sp, VDPU981_ADDR_TILE_INFO_LO);
    if (Value != 0u) {
      VpMemTable (Run->S->Name, (uint32_t)Item->Index, "tile-info", VDPU981_ADDR_TILE_INFO_LO, Value - B->DecGpu,
                  Run->DecCpu + B->Layout.Dec.TileInfo.Offset, VCODEC_AV1_TILE_INFO_SIZE);
    }
  }
  if (Run->Fr != NULL) {
    VPDA1_DUMP_FRAME *F = &Run->Fr[Run->FrameCount];

    memcpy (&F->Pic, &Pic, sizeof (Pic));
    if (Item->Dx.TileCount <= VCODEC_AV1_MAX_TILES) {
      memcpy (F->Tiles, Item->Dx.Tile, Item->Dx.TileCount * sizeof (F->Tiles[0]));
      F->TileCount = Item->Dx.TileCount;
    } else {
      snprintf (Why, Cap, "TileCount %u is above %u", (unsigned)Item->Dx.TileCount,
                (unsigned)VCODEC_AV1_MAX_TILES);
      Test (T, 0, Why);
      Run->Ok = 0;
      return 1;
    }
    F->Stream = Item->Stream;
    F->Bytes = Item->StreamBytes;
    memcpy (F->CdfIn, CdfIn, VCODEC_AV1_CDF_TABLE_SIZE);
    memcpy (F->Table, &Sp, RKG_VID_SUB_PRIV_SIZE);
    F->Out = Bo;
    F->Index = Item->Index;
    Run->FrameCount++;
  }
  Test (T, 1, "");
  return 1;
}

static int
Vpda1DumpSegment (const VPDA1_SEG *S, FILE *C, int Mem)
{
  VPDA1_MAX           M;
  VPDA1_DUMP          B;
  VPDA1_DUMP_FRAME   *Fr = NULL;
  VCODEC_AV1_SURFACE  Surfaces[VCODEC_AV1_SURFACE_COUNT];
  uint8_t            *CdfBase[VPDA1_SURFACE_POOL];
  uint8_t            *CdfCopy[VPDA1_SURFACE_POOL];
  uint8_t            *StreamCpu = NULL;
  uint8_t            *DecCpu = NULL;
  uint8_t            *JobCpu = NULL;
  VPDA1_DUMP_RUN      Run;
  char                Why[640];
  char                Name[96];
  char                T[160];
  uint32_t            I;
  int                 Ok = 1;

  snprintf (Name, sizeof (Name), "%s", S->Name);
  memset (CdfBase, 0, sizeof (CdfBase));
  memset (CdfCopy, 0, sizeof (CdfCopy));
  memset (Surfaces, 0, sizeof (Surfaces));
  memset (&Run, 0, sizeof (Run));
  if (Vpda1MaxPass (S, &M, Why, sizeof (Why)) == 0) {
    Info ("dump: %s: %s", Name, Why);
    snprintf (T, sizeof (T), "dump-%s-init", Name);
    Test (T, 0, Why);
    return 0;
  }
  if (Vpda1DumpBlocks (S, &M, &B, Why, sizeof (Why)) == 0) {
    Info ("dump: %s: %s", Name, Why);
    snprintf (T, sizeof (T), "dump-%s-init", Name);
    Test (T, 0, Why);
    return 0;
  }
  StreamCpu = (uint8_t *)calloc (1u, (size_t)B.Layout.StreamSize);
  DecCpu = (uint8_t *)calloc (1u, (size_t)B.Layout.Dec.Size);
  JobCpu = (uint8_t *)calloc (1u, (size_t)B.Layout.Job.Size);
  if ((StreamCpu == NULL) || (DecCpu == NULL) || (JobCpu == NULL)) {
    Info ("dump: %s: calloc failed for the stream, decoder or job block", Name);
    Ok = 0;
    goto Done;
  }
  for (I = 0u; I < VPDA1_SURFACE_POOL; I++) {
    CdfBase[I] = (uint8_t *)malloc ((size_t)VCODEC_AV1_CDF_COPY_SIZE + 63u);
    if (CdfBase[I] == NULL) {
      Info ("dump: %s: malloc(%u) failed for CDF copy %u", Name, (unsigned)VCODEC_AV1_CDF_COPY_SIZE,
            (unsigned)I);
      Ok = 0;
      goto Done;
    }
    CdfCopy[I] = (uint8_t *)(((uintptr_t)CdfBase[I] + 63u) & ~(uintptr_t)63u);
    memset (CdfCopy[I], 0, VCODEC_AV1_CDF_COPY_SIZE);
    Surfaces[I].LumaAddr = B.LumaGpu[I];
    Surfaces[I].ChromaAddr = B.ChromaGpu[I];
    Surfaces[I].MvAddr = B.MvGpu[I];
    Surfaces[I].Cdf = CdfCopy[I];
    Surfaces[I].Valid = 0u;
  }
  if (C != NULL) {
    Fr = (VPDA1_DUMP_FRAME *)calloc ((size_t)M.Frames, sizeof (VPDA1_DUMP_FRAME));
    if (Fr == NULL) {
      Info ("dump: %s: calloc failed for the frame store of the data file", Name);
      Ok = 0;
      goto Done;
    }
  }
  Info ("dump: %s: %u submitted frame(s), %ux%u, bit depth %u, tile columns %u; fake addresses from 0x%llX: stream "
        "0x%llX, decoder block 0x%llX, job block 0x%llX (CDF in at %u, out at %u), surfaces from 0x%llX",
        Name, (unsigned)M.Frames, B.Width, B.Height, B.BitDepth, B.MaxTileCols,
        (unsigned long long)VP_DUMP_BASE, (unsigned long long)B.StreamGpu, (unsigned long long)B.DecGpu,
        (unsigned long long)B.JobGpu, (unsigned)B.Layout.Job.CdfIn.Offset,
        (unsigned)B.Layout.Job.CdfOut.Offset, (unsigned long long)B.LumaGpu[0]);
  {
    uint32_t Visible = B.Height;
    uint32_t VisibleUv = (B.Height + 1u) / 2u;
    uint32_t Yt = (Visible < B.HeightAligned) ? (B.HeightAligned - Visible) : 0u;
    uint32_t Ut = (VisibleUv < (B.HeightAligned / 2u)) ? (B.HeightAligned / 2u - VisibleUv) : 0u;

    Info ("dump: %s: frame 0: diag: rows written below the visible height: y 0/%u, uv 0/%u (nothing is decoded here; "
          "the -av1 group reads the counts after a real decode)", Name, Yt, Ut);
  }
  if (Mem != 0) {
    /* 块图：码流、解码器级块、每作业块各一块，十块内部参考表面与十块后处理器输出各一块。 */
    char BlockName[32];

    VpMemMap (Name, "stream", B.StreamGpu, B.Layout.StreamSize);
    VpMemMap (Name, "dec", B.DecGpu, B.Layout.Dec.Size);
    VpMemMap (Name, "job", B.JobGpu, B.Layout.Job.Size);
    for (I = 0u; I < VPDA1_SURFACE_POOL; I++) {
      snprintf (BlockName, sizeof (BlockName), "ref[%u]", I);
      VpMemMap (Name, BlockName, B.LumaGpu[I], B.Layout.Ref.Size);
    }
    for (I = 0u; I < VPDA1_SURFACE_POOL; I++) {
      snprintf (BlockName, sizeof (BlockName), "output[%u]", I);
      VpMemMap (Name, BlockName, B.OutputGpu[I], B.Layout.Pp.Size);
    }
  }
  Run.S = S;
  Run.B = &B;
  Run.Surfaces = Surfaces;
  Run.StreamCpu = StreamCpu;
  Run.DecCpu = DecCpu;
  Run.JobCpu = JobCpu;
  Run.Fr = Fr;
  Run.Ok = 1;
  Run.Mem = Mem;
  if (Vpda1Walk (S, Vpda1DumpVisit, &Run, Why, sizeof (Why)) == 0) {
    Info ("dump: %s: %s", Name, Why);
    snprintf (T, sizeof (T), "dump-%s-init", Name);
    Test (T, 0, Why);
    Ok = 0;
  }
  if (Run.Ok == 0) {
    Ok = 0;
  }
  if ((C != NULL) && (Fr != NULL) && (Run.FrameCount > 0u)) {
    Vpda1DumpWriteC (C, S, &B, Fr, Run.FrameCount, Run.ItemCount, Run.Submit, Run.Surface);
  }

Done:
  free (Fr);
  free (StreamCpu);
  free (DecCpu);
  free (JobCpu);
  for (I = 0u; I < VPDA1_SURFACE_POOL; I++) {
    free (CdfBase[I]);
  }
  return Ok;
}

/* -dump -c 的 AV1 部分：打开数据文件（与 -c 的文件同目录的 vcodec_av1_vectors_data.h），
   写文件头与八段；C 为空时只打印。返回 1 = 全部成功。 */
static inline int
Vpda1DumpOpen (APP *A)
{
  FILE    *C = NULL;
  char     Path[520];
  uint32_t S;
  int      Ok = 1;

#if VDVA1_SEGMENT_COUNT == 0
  Info ("dump: the AV1 vector header is empty: vdecvecgen -av1 has not been run");
  (void)A;
  return 1;
#else
  if (A->DumpFile[0] != '\0') {
    Vpda1DumpDataPath (A->DumpFile, Path, sizeof (Path));
    C = fopen (Path, "wb");
    if (C == NULL) {
      Info ("dump: cannot open %s for writing", Path);
      return 0;
    }
    /* 生成命令写固定形式（与向量头同一写法）：不把调用给的路径抄进头文件，换机器、换工作树
       或加 -mem 时头文件内容不变。 */
    fprintf (C, "/*\n"
                " * Copyright © 2026 Meari\n"
                " * SPDX-License-Identifier: MIT AND BSD-2-Clause\n"
                " *\n"
                " * 码流部分：Copyright (c) 2016, Alliance for Open Media（BSD-2-Clause）\n"
                " */\n\n"
                "/*\n"
                " * 由 vdecprobe -dump -c 生成，不要手改；原样覆盖 mesa 树的\n"
                " * src/rockchip/vcodec/vcodec_av1_vectors_data.h（vcodec_av1_vectors_test.c 按这些数组\n"
                " * 重建同一份输入，再逐帧与库的输出核对）。\n"
                " * 生成命令：mesa\\tests\\out\\x64\\vdecprobe.exe -dump -c <vcodec_h264_vectors_data.h>\n"
                " * 向量：libaom 的八段 AV1 测试码流（来源与 SHA-1 见 vdecprobe_av1_vectors.h）；写表由\n"
                " * vcodec_av1 出表，头的 magic 与版本是 RKG_VID_SUB_PRIV_MAGIC 与\n"
                " * RKG_VID_SUB_PRIV_VERSION。地址从 0x%llX 起，每块之间按 4 KiB 对齐。数组按段名加\n"
                " * 前缀命名（k_dump_<段名>_*），以字节写出，测试按 sizeof 重组成结构，不依赖编译器的\n"
                " * 字段次序。每帧一行，帧号在注释里；每帧带 DXVA_PicParams_AV1 与 tile 表\n"
                " * （tiles 与 tile_count）、这一帧的 tile 数据（stream_data 按提交顺序首尾相接，起点在\n"
                " * stream_off）、CDF 输入表（cdf_in）、整张写表（table）与库的出参（out_*）。\n"
                " * submit 与 surface 按段里的每一项（含 show_existing_frame）各一项。\n"
                " */\n\n"
                "#ifndef VCODEC_AV1_VECTORS_DATA_H\n"
                "#define VCODEC_AV1_VECTORS_DATA_H\n\n"
                "#include <stdint.h>\n"
                "#include <windows.h>\n"
                "#include <dxva.h>\n"
                "#include <rk3588gpu_wddm.h>\n"
                "#include <vcodec_av1.h>\n\n", (unsigned long long)VP_DUMP_BASE);
  }
  for (S = 0u; S < VDVA1_SEGMENT_COUNT; S++) {
    VPDA1_SEG Seg;

    Vpda1SegFromBuiltin (&Seg, &k_vdva1_segments[S]);
    if (Vpda1DumpSegment (&Seg, C, A->DumpMem) == 0) {
      Ok = 0;
    }
  }
  if (C != NULL) {
    fprintf (C, "#endif /* VCODEC_AV1_VECTORS_DATA_H */\n");
    if (fclose (C) != 0) {
      Info ("dump: writing %s failed", Path);
      Ok = 0;
    } else if (Ok != 0) {
      Info ("dump: the AV1 data file was written to %s", Path);
    }
  }
  return Ok;
#endif
}
#endif /* VDECPROBE_AV1DEC_PURE */

#endif /* VDECPROBE_AV1DEC_H */
