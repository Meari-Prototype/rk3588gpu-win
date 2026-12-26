// test_present.c：hosttest_core 的用例之一，覆盖呈现与翻页——Present 分类、Blt 与 ColorFill、呈现 GPU 拷贝、提交分类、
//   分配的段与光圈段、翻页按分配记录的核对与翻页诊断。
// 各节的说明见 test/hosttest_core.c 开头。本文件单独编译，同 test/hosttest_core.c、其余 test/core/test_*.c 与 driver 下的
//   纯逻辑源文件链接成 hosttest_core.exe（test/run-core.ps1）；节的先后由 hosttest_core.c 的 main 决定。
//   跨文件共用的常量、类型、模拟器与各节入口在 hosttest_core.h 声明；只在本文件用到的辅助保持 static。
// 文档：TST-HOST-KMD
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "hosttest_core.h"

// =====================================================================================================================
// DSP-PRES-BLT present：DxgkDdiPresent 的分类——flip 接受，blt / fill / 其它回不支持
// =====================================================================================================================
// 原型与返回值 RKG_DISP_PRESENT_*（flip 0、blt 1、fill 2、其它 3）都取 dispout_calc.h；本体在 dispout_calc.c。

void
TestPresent (void)
{
  Section("DSP-PRES-BLT present");

  // DXGK_PRESENTFLAGS 的位 [SDK: d3dkmddi.h]：Blt 0x1、ColorFill 0x2、Flip 0x4、FlipWithNoWait 0x8、
  // FlipWithMultiPlaneOverlay 0x1000、RedirectedFlip 0x2000。
  Check(RkgDispCalcPresentClass(0x00000004u) == RKG_DISP_PRESENT_FLIP, "Flip 0x4 → flip");
  Check(RkgDispCalcPresentClass(0x00000008u) == RKG_DISP_PRESENT_FLIP, "FlipWithNoWait 0x8 → flip");
  Check(RkgDispCalcPresentClass(0x00001000u) == RKG_DISP_PRESENT_FLIP, "FlipWithMultiPlaneOverlay 0x1000 → flip");
  Check(RkgDispCalcPresentClass(0x00002000u) == RKG_DISP_PRESENT_FLIP, "RedirectedFlip 0x2000 → flip");
  Check(RkgDispCalcPresentClass(0x0000200Cu) == RKG_DISP_PRESENT_FLIP, "多个 flip 位同时置位 → flip");

  // 板上这次加载的两次 Present 都是 flags 0x1（GDI 上下文，内核态位块传输）
  Check(RkgDispCalcPresentClass(0x00000001u) == RKG_DISP_PRESENT_BLT, "板上原文 flags 0x1（Blt）→ blt");
  Check(RkgDispCalcPresentClass(0x00000002u) == RKG_DISP_PRESENT_FILL, "ColorFill 0x2 → fill");
  Check(RkgDispCalcPresentClass(0x00000003u) == RKG_DISP_PRESENT_BLT, "Blt 与 ColorFill 都置位 → 按 blt");
  Check(RkgDispCalcPresentClass(0x00000005u) == RKG_DISP_PRESENT_BLT, "Flip 与 Blt 都置位 → 按 blt（不是 flip）");
  Check(RkgDispCalcPresentClass(0x00000006u) == RKG_DISP_PRESENT_FILL, "Flip 与 ColorFill 都置位 → 按 fill（不是 flip）");
  Check(RkgDispCalcPresentClass(0x00000021u) == RKG_DISP_PRESENT_BLT, "Blt 带 DstColorKey 0x20 → blt");

  Check(RkgDispCalcPresentClass(0x00000000u) == RKG_DISP_PRESENT_OTHER, "没有类别位 → 其它");
  Check(RkgDispCalcPresentClass(0x00000040u) == RKG_DISP_PRESENT_OTHER, "只有 LinearToSrgb 0x40 → 其它");
  Check(RkgDispCalcPresentClass(0x80000000u) == RKG_DISP_PRESENT_OTHER, "只有保留位 → 其它");
}

// =====================================================================================================================
// DSP-PRES-BLT blt：Blt / ColorFill 的三个纯函数——矩形核对（不静默裁剪）、按 32 位字的行拷贝与颜色填充
// =====================================================================================================================
// 原型、矩形类型 RKG_DISP_BLT_RECT 与 RkgDispCalcBltItems 的结果码 RKG_DISP_BLT_ITEMS_* 都取 dispout_calc.h
// （驱动与 dispout_calc.c 用同一份）。

static int
BltRectIs (const RKG_DISP_BLT_RECT *R, int32_t Left, int32_t Top, int32_t Right, int32_t Bottom)
{
  return R->left == Left && R->top == Top && R->right == Right && R->bottom == Bottom;
}

void
TestBlt (void)
{
  RKG_DISP_BLT_RECT Src;
  RKG_DISP_BLT_RECT Dst;
  RKG_DISP_BLT_RECT Clip;
  uint32_t    Row[8];
  uint32_t    Fill[16];
  const uint32_t SrcRow[3] = { 0x11223344u, 0x55667788u, 0x99AABBCCu };
  uint32_t    i;

  Section("DSP-PRES-BLT blt");

  // 矩形：整屏与 1:1 的子矩形接受；裁剪、越界、尺寸不等、空矩形都拒绝
  Src.left = 0; Src.top = 0; Src.right = 1920; Src.bottom = 1080;
  Dst = Src;
  Clip.left = Clip.top = Clip.right = Clip.bottom = -7;
  Check(RkgDispCalcBltRect(&Src, &Dst, 1920, 1080, 1920, 1080, &Clip) == 1 &&
        BltRectIs(&Clip, 0, 0, 1920, 1080), "整屏 1920x1080：接受，Clip 覆盖整屏");

  Src.left = 100; Src.top = 50; Src.right = 300; Src.bottom = 250;
  Dst.left = 500; Dst.top = 400; Dst.right = 700; Dst.bottom = 600;
  Check(RkgDispCalcBltRect(&Src, &Dst, 1920, 1080, 1920, 1080, &Clip) == 1 &&
        BltRectIs(&Clip, 100, 50, 300, 250), "源/目的同尺寸且都在表面内：接受");

  Src.left = -1; Src.right = 299;
  Check(RkgDispCalcBltRect(&Src, &Dst, 1920, 1080, 1920, 1080, &Clip) == 0 &&
        BltRectIs(&Clip, 0, 0, 0, 0), "源矩形越出左边（-1）：拒绝并清空 Clip");

  Src.left = 100; Src.right = 300; Src.left = 0; Src.right = 1921;
  Check(RkgDispCalcBltRect(&Src, &Dst, 1920, 1080, 1920, 1080, &Clip) == 0, "源矩形越出右边（1921）：拒绝");

  Src.left = 100; Src.right = 300;
  Dst.top = 0; Dst.bottom = 1081;
  Check(RkgDispCalcBltRect(&Src, &Dst, 1920, 1080, 1920, 1080, &Clip) == 0, "目的矩形越出下边（1081）：拒绝");

  Dst.top = 400; Dst.bottom = 599;             // 高度 199，源 200
  Check(RkgDispCalcBltRect(&Src, &Dst, 1920, 1080, 1920, 1080, &Clip) == 0, "源/目的高度不等（不做拉伸）：拒绝");

  Dst.top = 400; Dst.bottom = 600;
  Dst.left = 700; Dst.right = 500;             // 右 < 左
  Check(RkgDispCalcBltRect(&Src, &Dst, 1920, 1080, 1920, 1080, &Clip) == 0, "目的矩形为空（right <= left）：拒绝");

  Dst.left = 500; Dst.right = 700;
  Check(RkgDispCalcBltRect(&Src, &Dst, 0, 1080, 1920, 1080, &Clip) == 0, "源表面宽为 0：拒绝");
  Check(RkgDispCalcBltRect(NULL, &Dst, 1920, 1080, 1920, 1080, &Clip) == 0, "源矩形指针为 NULL：拒绝");
  Check(RkgDispCalcBltRect(&Src, &Dst, 1920, 1080, 1920, 1080, NULL) == 1, "Clip 输出可为 NULL");

  // 行拷贝：只写 WidthPixels 个字，前后哨兵不动
  for (i = 0; i < 8; i++) {
    Row[i] = 0xDEADBEEFu;
  }
  Check(RkgDispCalcBltRow(&Row[1], SrcRow, 3) == 3 && Row[1] == SrcRow[0] && Row[2] == SrcRow[1] &&
        Row[3] == SrcRow[2] && Row[0] == 0xDEADBEEFu && Row[4] == 0xDEADBEEFu,
        "行拷贝 3 个 32 位像素：只写这 3 个字，哨兵不动");
  Check(RkgDispCalcBltRow(NULL, SrcRow, 3) == 0 && RkgDispCalcBltRow(Row, NULL, 3) == 0 &&
        RkgDispCalcBltRow(Row, SrcRow, 0) == 0 && Row[0] == 0xDEADBEEFu,
        "行拷贝：NULL / 0 宽 → 0，一个字节不写");

  // 颜色填充：按行距写 WidthPixels x Height，行间与末尾的哨兵不动；行距装不下一行时一个像素都不写
  for (i = 0; i < 16; i++) {
    Fill[i] = 0xA5A5A5A5u;
  }
  Check(RkgDispCalcFillRect(Fill, 16, 2, 2, 0x11223344u) == 16 &&
        Fill[0] == 0x11223344u && Fill[1] == 0x11223344u && Fill[2] == 0xA5A5A5A5u &&
        Fill[4] == 0x11223344u && Fill[5] == 0x11223344u && Fill[6] == 0xA5A5A5A5u,
        "填充 2x2、行距 16 字节：写 16 字节，行间空隙与末尾哨兵不动");

  for (i = 0; i < 16; i++) {
    Fill[i] = 0xA5A5A5A5u;
  }
  Check(RkgDispCalcFillRect(Fill, 4, 2, 2, 0xFFFFFFFFu) == 0 && Fill[0] == 0xA5A5A5A5u && Fill[1] == 0xA5A5A5A5u,
        "填充：行距 4 字节装不下一行（8 字节）→ 0，一个像素都不写");
  Check(RkgDispCalcFillRect(NULL, 16, 2, 2, 0) == 0 && RkgDispCalcFillRect(Fill, 16, 0, 2, 0) == 0 &&
        RkgDispCalcFillRect(Fill, 16, 2, 0, 0) == 0,
        "填充：NULL / 0 宽 / 0 高 → 0");

  // 读 pAllocationInfo 的哪几项：只按标志定，项数不参与（项数 NumSrcAllocations/NumDstAllocations 是上下文分配的
  // 个数，系统对应用的位块呈现填 0，不说明表面是否存在）。开发板实测：应用呈现到达时 NumSrcAllocations 0、
  // NumDstAllocations 0、flags 0x1；按 SDK 字段另输入设想值 1/1 与 0xFFFFFFFF。
  Check(RkgDispCalcBltItems(1u, 0u, 0u) == (RKG_DISP_BLT_ITEMS_DST | RKG_DISP_BLT_ITEMS_SRC),
        "Blt、源 0 目的 0（开发板实测，flags 0x1）→ 仍读源与目的两项，不拒");
  Check(RkgDispCalcBltItems(1u, 1u, 1u) == (RKG_DISP_BLT_ITEMS_DST | RKG_DISP_BLT_ITEMS_SRC) &&
        RkgDispCalcBltItems(1u, 0xFFFFFFFFu, 0xFFFFFFFFu) == (RKG_DISP_BLT_ITEMS_DST | RKG_DISP_BLT_ITEMS_SRC),
        "Blt、项数 1/1 与 0xffffffff → 同样读源与目的两项");
  Check(RkgDispCalcBltItems(0u, 0u, 0u) == RKG_DISP_BLT_ITEMS_DST,
        "ColorFill、项数 0（开发板实测的 0/0 同形）→ 只读目的，不读源那一项");
  Check(RkgDispCalcBltItems(0u, 1u, 1u) == RKG_DISP_BLT_ITEMS_DST,
        "ColorFill（源 1 目的 1）→ 只读目的");
  Check(RkgDispCalcBltItems(1u, 0u, 1u) == (RKG_DISP_BLT_ITEMS_DST | RKG_DISP_BLT_ITEMS_SRC) &&
        RkgDispCalcBltItems(1u, 1u, 0u) == (RKG_DISP_BLT_ITEMS_DST | RKG_DISP_BLT_ITEMS_SRC),
        "源 0 或目的 0 都不再拒（项数不是源与目的表面是否存在的依据，拒绝只看句柄认不出）");

  // 表面布局：两条 Blt 路线只放行线性。用户态按 RKG_SURF_DESC.Layout 只送 0、1；2 与 0xFFFFFFFF 是"未定"值。
  // 开发板上还没有 Blt 呈现收到非线性表面的记录（用户态已绕开 AFBC），这四个值都按接口取值输入。
  Check(RkgDispCalcBltLayoutOk(0u) == RKG_DISP_PBLT_OK,
        "布局 0（线性，RKG_SURF_DESC.Layout 的线性取值）→ 接受");
  Check(RkgDispCalcBltLayoutOk(RKG_DISP_LAYOUT_AFBC) == RKG_DISP_PBLT_E_TILED,
        "布局 1（AFBC，RKG_SURF_DESC.Layout 的 AFBC 取值）→ E_TILED");
  Check(RkgDispCalcBltLayoutOk(2u) == RKG_DISP_PBLT_E_TILED &&
        RkgDispCalcBltLayoutOk(0xFFFFFFFFu) == RKG_DISP_PBLT_E_TILED,
        "布局 2 与 0xffffffff（未定值）→ 同样拒绝，认不出的布局不能当线性写");
  Check(RKG_DISP_PBLT_E_TILED == 20u && RKG_DISP_PBLT_E_COUNT == 21u &&
        (1u << RKG_DISP_PBLT_E_TILED) == 0x00100000u,
        "原因码 20、个数 21，位图位 1<<20 = 0x00100000 放得进 LONG");
  {
    // 20 号加在末尾：1～19 的原因串逐个不变（日志按串排障，串变了等于换了原因）。19 条写成表逐条比。
    static const char *const Names[19] = {
      "missing arguments", "registration magic", "registration version", "registration flags",
      "registration queue index", "workgroup size", "template stream", "surface format",
      "surface address", "surface pitch", "surface geometry", "present rectangle",
      "stretch blt", "subrect outside the destination rectangle", "too many subrects",
      "instruction output buffer", "parameter block address", "instruction registers",
      "no 10-bit conversion template in the version-1 registration"
    };
    uint32_t Bad = 0;

    for (i = 0; i < 19u; i++) {
      if (strcmp(RkgDispCalcPBltReasonName(i + 1u), Names[i]) != 0) {
        Bad++;
      }
    }
    Check(Bad == 0u && strcmp(RkgDispCalcPBltReasonName(RKG_DISP_PBLT_E_TILED), "surface layout not linear") == 0,
          "原因码 1～19 的原因串逐个不变，新增的 20 号是 surface layout not linear");
  }
}

// =====================================================================================================================
// DSP-PRES-BLT pblt（含 10 位转换）：呈现 GPU 拷贝的契约与纯函数——核用户态的登记（第 1 / 2 版）、
// 按（源，目的）两个格式选模板（普通 / 红蓝交换 / 10 位转换）、算每个子矩形的参数块与工作组数、
// 编码 REQ_RESOURCE / MOV48 / MOV32 / CALL。契约类型在 rk3588gpu_uapi.h（RKG_PRESENT_BLT_REG）与 rk3588gpu_wddm.h
// （RKG_PRESENT_BLT_PARAMS、RKG_SUB_F_PRESENT_BLT）；表面与一帧的描述 RKG_DISP_PBLT_SURF / RKG_DISP_PBLT_FRAME
// 在纯头 dispout_calc.h（内核与 dispout_calc.c 用同一份，本文件直接包含）。原因码 RKG_DISP_PBLT_E_*、模板块数上限
// RKG_DISP_PBLT_OPS_MAX 与红蓝交换码 RKG_DISP_PBLT_SWAP_*（0x100 起，与原因码分开取值，两者都可能进
// RkgDispCalcPBltReasonName）同样取这个头。
// =====================================================================================================================

// 一帧的骨架：源与目的两块、给定尺寸的整块矩形、工作组 64。用例按需改字段。
static void
PbltFrame(RKG_DISP_PBLT_FRAME *F, uint64_t SrcVa, uint64_t DstVa, uint32_t Width, uint32_t Height, uint32_t Pitch,
          uint32_t GroupSize)
{
  memset(F, 0, sizeof(*F));
  F->Src.Va = SrcVa;
  F->Src.Width = Width;
  F->Src.Height = Height;
  F->Src.Pitch = Pitch;
  F->Src.Format = 21u;                       // D3DDDIFMT_A8R8G8B8
  F->Dst.Va = DstVa;
  F->Dst.Width = Width;
  F->Dst.Height = Height;
  F->Dst.Pitch = Pitch;
  F->Dst.Format = 21u;
  F->SrcRect.left = 0;
  F->SrcRect.top = 0;
  F->SrcRect.right = (int32_t)Width;
  F->SrcRect.bottom = (int32_t)Height;
  F->DstRect = F->SrcRect;
  F->GroupSize = GroupSize;
}

// 用生产编码函数生成一帧的完整 DMA 内容。执行器只认五种操作码（NOP、MOV48、MOV32、CALL、REQ_RESOURCE），CALL 在
// 核寄存器后按立即返回处理。REQ_RESOURCE 的操作码 34 与位定义按 genxml 的 CS REQ_RESOURCE（Compute 第 0 位、
// Fragment 第 1 位、Tiler 第 2 位、IDVS 第 3 位）在这里另写一份，与 dispout_calc.c 的编码对照。
#define HT_PBLT_DMA_MAX_BYTES 584u
#define HT_PBLT_OP_REQ_RES    34u
#define HT_PBLT_RES_COMPUTE   0x1u
#define HT_PBLT_RES_FRAGMENT  0x2u
#define HT_PBLT_RES_TILER     0x4u
#define HT_PBLT_RES_IDVS      0x8u
#define HT_PBLT_CALL_ADDR_REG 16u
#define HT_PBLT_CALL_LEN_REG  94u

static int
PbltBuildDma (uint64_t DmaVa, uint64_t TemplateVa, uint32_t TemplateSize,
              const RKG_PRESENT_BLT_PARAMS *Params, uint32_t Ops, uint64_t *Dma, uint32_t DmaSize,
              uint32_t *StreamSize, uint32_t *DmaAdvance, uint32_t *TotalBytes)
{
  uint32_t NewStreamSize = 0u;
  uint32_t LayoutStream = 0u;
  uint32_t Reason = 0u;
  uint32_t Advance = RkgDispCalcPBltStream(DmaVa, TemplateVa, TemplateSize, 92u, 16u, 94u,
                                           Params, Ops, Dma, DmaSize, &NewStreamSize, &Reason);

  if (Advance == 0u) {
    return 0;
  }
  *StreamSize = NewStreamSize;
  *DmaAdvance = Advance;                     // 编码函数的返回值：dispout_pblt.c 按它前移 pDmaBuffer
  *TotalBytes = RkgDispCalcPBltLayout(Ops, &LayoutStream);   // dispout_pblt.c 第 6 步按它判 DMA 够不够
  return 1;
}

static int
PbltFindParam (const uint64_t *Dma, uint32_t TotalBytes, const RKG_PRESENT_BLT_PARAMS *Param)
{
  const uint8_t *Raw = (const uint8_t *)Dma;
  int Found = -1;
  uint32_t Off;

  for (Off = 0; Off + sizeof(*Param) <= TotalBytes; Off += 8u) {
    if (memcmp(Raw + Off, Param, sizeof(*Param)) == 0) {
      if (Found >= 0) {
        return -2;
      }
      Found = (int)Off;
    }
  }
  return Found;
}

static void
PbltCheckDma (const char *Label, uint64_t DmaVa, uint64_t TemplateVa, uint32_t TemplateSize,
              const RKG_PRESENT_BLT_PARAMS *Params, uint32_t Ops, const uint64_t *Dma,
              uint32_t StreamSize, uint32_t DmaAdvance, uint32_t TotalBytes)
{
  uint32_t Regs[256] = { 0u };
  int ParamOff[RKG_DISP_PBLT_OPS_MAX];
  uint32_t Calls = 0u;
  uint32_t ReqRes = 0u;
  uint32_t StreamOff = TotalBytes - StreamSize;   // 参数块在前，指令区从这里到布局的总占用 TotalBytes
  uint32_t Pc = StreamOff;
  uint32_t i;
  int ParamsOutside = 1;

  for (i = 0; i < Ops; i++) {
    ParamOff[i] = PbltFindParam(Dma, TotalBytes, &Params[i]);
    Check(ParamOff[i] >= 0, "%s: parameter block %u occurs exactly once (result %d)", Label, i, ParamOff[i]);
    if (ParamOff[i] < 0) {
      return;
    }
    if ((uint32_t)ParamOff[i] + (uint32_t)sizeof(Params[i]) > StreamOff) {
      ParamsOutside = 0;
    }
  }
  Check(StreamSize != 0u && (StreamSize & 7u) == 0u && StreamSize <= TotalBytes && (StreamOff & 63u) == 0u,
        "%s: stream range is nonempty, aligned, 64-byte aligned at offset %u, and inside the DMA allocation", Label,
        StreamOff);
  Check(DmaAdvance == TotalBytes && StreamOff + StreamSize == DmaAdvance,
        "%s: pDmaBuffer advance %u returned by the encoder equals the layout footprint %u and ends at the stream end "
        "(%u + %u)", Label, DmaAdvance, TotalBytes, StreamOff, StreamSize);
  Check(StreamSize == 8u + Ops * 32u, "%s: instruction range is %u bytes, expected %u (REQ_RESOURCE + %u x 32)",
        Label, StreamSize, 8u + Ops * 32u, Ops);
  Check(TotalBytes == 8u + Ops * 96u, "%s: instruction plus parameter footprint is %u bytes, expected %u",
        Label, TotalBytes, 8u + Ops * 96u);
  // 指令区第一条是 REQ_RESOURCE：申请计算（模板流的 RUN_COMPUTE 要它）、分块与 IDVS（PanVK 0 号队列原本持有的），
  // 不申请片元；保留位全 0。
  Check(Dma[StreamOff / 8u] == (((uint64_t)HT_PBLT_OP_REQ_RES << 56) |
                                (HT_PBLT_RES_COMPUTE | HT_PBLT_RES_TILER | HT_PBLT_RES_IDVS)),
        "%s: the first instruction at 0x%x is REQ_RESOURCE compute|tiler|idvs (0x%016llx)", Label, StreamOff,
        (unsigned long long)Dma[StreamOff / 8u]);
  Check(ParamsOutside != 0, "%s: no parameter-block byte is inside [StreamAddr, StreamAddr + StreamSize)", Label);

  while (Pc < TotalBytes) {
    uint64_t Ins = Dma[Pc / 8u];
    uint32_t Op = (uint32_t)(Ins >> 56);

    if (Op == 0u) {
      Pc += 8u;
      continue;
    }
    if (Op == 1u) {
      uint32_t Reg = (uint32_t)((Ins >> 48) & 0xFFu);
      uint64_t Value = Ins & 0xFFFFFFFFFFFFull;

      if (Reg == 255u) {
        Check(0, "%s: MOV48 at 0x%x overflows the register pair", Label, Pc);
        break;
      }
      Regs[Reg] = (uint32_t)Value;
      Regs[Reg + 1u] = (uint32_t)(Value >> 32);
    } else if (Op == 2u) {
      uint32_t Reg = (uint32_t)((Ins >> 48) & 0xFFu);
      Regs[Reg] = (uint32_t)Ins;
    } else if (Op == HT_PBLT_OP_REQ_RES) {
      Check(Calls == 0u && ReqRes == 0u, "%s: REQ_RESOURCE at 0x%x comes once, before the first CALL", Label, Pc);
      Check((Ins & HT_PBLT_RES_COMPUTE) != 0u, "%s: REQ_RESOURCE at 0x%x requests compute for the template's "
            "RUN_COMPUTE", Label, Pc);
      ReqRes++;
    } else if (Op == 32u) {
      uint32_t AddrReg = (uint32_t)((Ins >> 40) & 0xFFu);
      uint32_t LenReg = (uint32_t)((Ins >> 32) & 0xFFu);
      uint64_t Target;
      uint64_t ParamVa;

      if (Calls >= Ops || AddrReg == 255u || ReqRes == 0u) {
        Check(0, "%s: invalid CALL at 0x%x (call %u, address register %u)", Label, Pc, Calls, AddrReg);
        break;
      }
      Target = (uint64_t)Regs[AddrReg] | ((uint64_t)Regs[AddrReg + 1u] << 32);
      ParamVa = (uint64_t)Regs[92] | ((uint64_t)Regs[93] << 32);
      Check(AddrReg == HT_PBLT_CALL_ADDR_REG && LenReg == HT_PBLT_CALL_LEN_REG,
            "%s: CALL %u uses r%u:r%u and length r%u", Label, Calls, AddrReg, AddrReg + 1u, LenReg);
      Check(Target == TemplateVa, "%s: CALL %u target 0x%llx, expected template 0x%llx",
            Label, Calls, Target, TemplateVa);
      Check(Regs[LenReg] == TemplateSize, "%s: CALL %u length %u, expected %u",
            Label, Calls, Regs[LenReg], TemplateSize);
      Check(ParamVa == DmaVa + (uint32_t)ParamOff[Calls],
            "%s: CALL %u parameter address 0x%llx, expected 0x%llx",
            Label, Calls, ParamVa, DmaVa + (uint32_t)ParamOff[Calls]);
      // 模板源没有 CALL；这里核目标与长度后按返回处理，环序言加模板至多两层。
      Calls++;
    } else {
      Check(0, "%s: unsupported opcode %u at 0x%x", Label, Op, Pc);
      break;
    }
    Pc += 8u;
  }
  Check(Pc == DmaAdvance, "%s: interpreter stopped at the DMA write point %u (StreamAddr + StreamSize)", Label,
        DmaAdvance);
  Check(Calls == Ops, "%s: interpreter checked %u CALL instructions, expected %u", Label, Calls, Ops);
  Check(ReqRes == 1u, "%s: interpreter saw %u REQ_RESOURCE instruction(s), expected 1", Label, ReqRes);
}

void
TestPBlt (void)
{
  RKG_PRESENT_BLT_REG Reg;
  RKG_PRESENT_BLT_PARAMS Params[RKG_DISP_PBLT_OPS_MAX];
  RKG_DISP_PBLT_FRAME       F;
  RKG_DISP_BLT_RECT         Subs[7];
  uint32_t            Reason;
  uint32_t            Ops;
  uint64_t            Instrs[4];
  uint32_t            i;

  Section("DSP-PRES-BLT pblt");

  // 契约：登记的载荷 48 字节、参数块 64 字节，码 0xC41，提交标志 bit1
  Check(sizeof(RKG_PRESENT_BLT_REG) == 48u && sizeof(RKG_PRESENT_BLT_PARAMS) == 64u,
        "契约尺寸：RKG_PRESENT_BLT_REG 48 字节、RKG_PRESENT_BLT_PARAMS 64 字节");
  Check(RKG_PRESENT_BLT_REG_MAGIC == 0x50424752u && RKG_PRESENT_BLT_REG_VERSION == 1u &&
        RKG_PRESENT_BLT_REG_VERSION_2 == 2u,
        "登记魔数 0x50424752（'PBRG'）、版本 1 与第 2 版常量 2");
  Check(RKGPU_FN_PRESENT_BLT_REG == 0xC41u, "渲染类 Escape 码 0xC41");
  Check(RKG_SUB_F_PRESENT_BLT == 0x0002u && (RKG_SUB_F_PRESENT_BLT & RKG_SUB_F_EMPTY_SYNC) == 0u,
        "提交标志：present blt 是 bit1（0x0002），与空流同步位不重叠");
  Check(RKG_PRESENT_BLT_CALL_ADDR_REG == 16u,
        "register contract: the template CALL target pair is r16:r17 (COMPUTE.SPD_0)");
  // 10 位源格式与参数块字节序：分配记录里 DXGI_R10G10B10A2 转成 D3DDDIFMT_A2B10G10R10（31）
  // 转换模板按参数块 Reserved[0] 决定写哪一种字节序。
  Check(RKG_PRESENT_BLT_FMT_10BIT == 31u && RKG_PRESENT_BLT_TEMPLATE_ALIGN == 64u &&
        RKG_PRESENT_BLT_ORDER_BGRA == 0u && RKG_PRESENT_BLT_ORDER_RGBA == 1u,
        "10 位源格式 A2B10G10R10（31）、模板流对齐 64、参数块字节序 0/1");

  // 合法登记（模板流地址与长度按用户态编出来的规模取：48 字节一段、两段各自 4 KiB 页内的设想地址）[推断]
  memset(&Reg, 0, sizeof(Reg));
  Reg.Magic = RKG_PRESENT_BLT_REG_MAGIC;
  Reg.Version = RKG_PRESENT_BLT_REG_VERSION;
  Reg.SrcFormat = 21u;
  Reg.GroupSize = 64u;
  Reg.QueueIndex = 0u;
  Reg.TemplateSize = 48u;
  Reg.SwapSize = 48u;
  Reg.TemplateVa = 0x200000ull;
  Reg.SwapVa = 0x201000ull;
  Check(RkgDispCalcPBltRegCheck(&Reg, 1u) == RKG_DISP_PBLT_OK, "合法登记（1 条队列、组 64、两段 48 字节）→ 通过");
  Check(RkgDispCalcPBltRegCheck(&Reg, 1u) == RKG_DISP_PBLT_OK && RkgDispCalcPBltRegCheck(&Reg, 8u) == RKG_DISP_PBLT_OK,
        "队列数比登记号大也通过（没有越界）");
  // 板上那次登记的原值照收（第 1 版，没有转换模板流）
  {
    RKG_PRESENT_BLT_REG Board;

    memset(&Board, 0, sizeof(Board));
    Board.Magic = 0x50424752u;
    Board.Version = 1u;
    Board.SrcFormat = 21u;
    Board.Flags = 0u;
    Board.GroupSize = 64u;
    Board.QueueIndex = 0u;
    Board.TemplateSize = 120u;
    Board.SwapSize = 120u;
    Board.Reserved = 0u;
    Board.TemplateVa = 0x29980ull;
    Board.SwapVa = 0x29a00ull;
    Check(RkgDispCalcPBltRegCheck(&Board, 1u) == RKG_DISP_PBLT_OK,
          "板上登记原值（第 1 版：template 29980/120 swap 29a00/120 reserved 0）→ 照收");
  }
  // 源格式是 D3DDDIFORMAT：21 / 22 是内存序 BGRA 的一族，32 / 33（D3DDDIFMT_A8B8G8R8 / X8B8G8R8）是 RGBA 的一族
  // [SDK: shared/d3dukmdt.h]：87 / 88 是 DXGI_FORMAT_B8G8R8A8 / B8G8R8X8_UNORM 的值，不是 D3DDDIFORMAT。
  Reg.SrcFormat = 32u;
  Check(RkgDispCalcPBltRegCheck(&Reg, 1u) == RKG_DISP_PBLT_OK, "源格式 32（A8B8G8R8）也接受");
  Reg.SrcFormat = 22u;
  Check(RkgDispCalcPBltRegCheck(&Reg, 1u) == RKG_DISP_PBLT_OK, "源格式 22（X8R8G8B8）也接受");
  Reg.SrcFormat = 33u;
  Check(RkgDispCalcPBltRegCheck(&Reg, 1u) == RKG_DISP_PBLT_OK, "源格式 33（X8B8G8R8）也接受");
  Reg.SrcFormat = 87u;
  Check(RkgDispCalcPBltRegCheck(&Reg, 1u) == RKG_DISP_PBLT_E_FORMAT,
        "源格式 87（DXGI_FORMAT_B8G8R8A8_UNORM 的值，不是 D3DDDIFORMAT）→ surface format");
  Reg.SrcFormat = 31u;
  Check(RkgDispCalcPBltRegCheck(&Reg, 1u) == RKG_DISP_PBLT_E_FORMAT, "第 1 版不收 10 位源格式 31 → surface format");
  Reg.SrcFormat = 21u;

  // 魔数、版本、标志、队列号
  Reg.Magic = 0x12345678u;
  Check(RkgDispCalcPBltRegCheck(&Reg, 1u) == RKG_DISP_PBLT_E_MAGIC, "魔数错 → registration magic");
  Reg.Magic = RKG_PRESENT_BLT_REG_MAGIC;
  Reg.Version = 3u;
  Check(RkgDispCalcPBltRegCheck(&Reg, 1u) == RKG_DISP_PBLT_E_VERSION, "版本 3（只认 1 与 2）→ registration version");
  Reg.Version = RKG_PRESENT_BLT_REG_VERSION_2;
  Reg.Reserved = 48u;
  Check(RkgDispCalcPBltRegCheck(&Reg, 1u) == RKG_DISP_PBLT_OK, "第 2 版（Reserved 48 字节的转换模板流）→ 通过");
  Reg.Reserved = 0u;
  Check(RkgDispCalcPBltRegCheck(&Reg, 1u) == RKG_DISP_PBLT_E_TEMPLATE, "第 2 版缺转换模板（Reserved 0）→ template stream");
  Reg.Reserved = RKG_PRESENT_BLT_TEMPLATE_MAX + 1u;
  Check(RkgDispCalcPBltRegCheck(&Reg, 1u) == RKG_DISP_PBLT_E_TEMPLATE, "第 2 版转换模板流超上限（4097）→ template stream");
  Reg.Reserved = 48u;
  Reg.SrcFormat = 31u;
  Check(RkgDispCalcPBltRegCheck(&Reg, 1u) == RKG_DISP_PBLT_OK, "第 2 版收 10 位源格式 31（A2B10G10R10）→ 通过");
  Reg.SrcFormat = 21u;
  Reg.Version = RKG_PRESENT_BLT_REG_VERSION;
  Reg.Reserved = 0u;
  Reg.Flags = 0x1u;
  Check(RkgDispCalcPBltRegCheck(&Reg, 1u) == RKG_DISP_PBLT_E_FLAGS, "保留标志位非 0 → registration flags");
  Reg.Flags = 0u;
  Reg.QueueIndex = 1u;
  Check(RkgDispCalcPBltRegCheck(&Reg, 1u) == RKG_DISP_PBLT_E_QUEUE, "队列号 1 而上下文只有 1 条队列 → registration queue index");
  Reg.QueueIndex = 0u;

  // 工作组尺寸：0、不是 4 的倍数、超上限
  Reg.GroupSize = 0u;
  Check(RkgDispCalcPBltRegCheck(&Reg, 1u) == RKG_DISP_PBLT_E_GROUP, "工作组尺寸 0 → workgroup size");
  Reg.GroupSize = 2u;
  Check(RkgDispCalcPBltRegCheck(&Reg, 1u) == RKG_DISP_PBLT_E_GROUP, "工作组尺寸 2（不是 4 的倍数）→ workgroup size");
  Reg.GroupSize = 2048u;
  Check(RkgDispCalcPBltRegCheck(&Reg, 1u) == RKG_DISP_PBLT_E_GROUP, "工作组尺寸 2048（超上限 1024）→ workgroup size");
  Reg.GroupSize = 4u;
  Check(RkgDispCalcPBltRegCheck(&Reg, 1u) == RKG_DISP_PBLT_OK && Reg.GroupSize == 4u, "工作组尺寸 4（下限）→ 通过");
  Reg.GroupSize = 1024u;
  Check(RkgDispCalcPBltRegCheck(&Reg, 1u) == RKG_DISP_PBLT_OK, "工作组尺寸 1024（上限）→ 通过");
  Reg.GroupSize = 64u;

  // 模板流：地址为 0、长度为 0、长度超上限
  Reg.TemplateVa = 0ull;
  Check(RkgDispCalcPBltRegCheck(&Reg, 1u) == RKG_DISP_PBLT_E_TEMPLATE, "普通模板流地址为 0 → template stream");
  Reg.TemplateVa = 0x200000ull;
  Reg.SwapVa = 0ull;
  Check(RkgDispCalcPBltRegCheck(&Reg, 1u) == RKG_DISP_PBLT_E_TEMPLATE, "交换模板流地址为 0 → template stream");
  Reg.SwapVa = 0x201000ull;
  Reg.TemplateSize = 0u;
  Check(RkgDispCalcPBltRegCheck(&Reg, 1u) == RKG_DISP_PBLT_E_TEMPLATE, "普通模板流长度为 0 → template stream");
  Reg.TemplateSize = RKG_PRESENT_BLT_TEMPLATE_MAX + 1u;
  Check(RkgDispCalcPBltRegCheck(&Reg, 1u) == RKG_DISP_PBLT_E_TEMPLATE, "普通模板流超上限（4097）→ template stream");
  Reg.TemplateSize = 48u;
  Reg.SwapSize = RKG_PRESENT_BLT_TEMPLATE_MAX + 1u;
  Check(RkgDispCalcPBltRegCheck(&Reg, 1u) == RKG_DISP_PBLT_E_TEMPLATE, "交换模板流超上限 → template stream");
  Reg.SwapSize = 48u;
  // 对齐与 48 位：用户态按 64 字节对齐排三段模板流，转换流地址按 SwapVa + align64(SwapSize) 派生，只有 SwapVa 对齐时
  // 才成立；整段越过 48 位时 MOV48 写不下。
  Reg.SwapVa = 0x201010ull;
  Check(RkgDispCalcPBltRegCheck(&Reg, 1u) == RKG_DISP_PBLT_E_TEMPLATE, "交换模板流地址 201010（不按 64 对齐）→ template stream");
  Reg.SwapVa = 0x201000ull;
  Reg.TemplateVa = 0x200020ull;
  Check(RkgDispCalcPBltRegCheck(&Reg, 1u) == RKG_DISP_PBLT_E_TEMPLATE, "普通模板流地址 200020（不按 64 对齐）→ template stream");
  Reg.TemplateVa = 0x200000ull;
  Reg.SwapVa = 0xFFFFFFFFFFC0ull;                  // 最后一个 64 字节块，48 字节放得下
  Check(RkgDispCalcPBltRegCheck(&Reg, 1u) == RKG_DISP_PBLT_OK, "交换模板流在 48 位末尾（ffffffffffc0/48）→ 通过");
  Reg.SwapSize = 96u;
  Check(RkgDispCalcPBltRegCheck(&Reg, 1u) == RKG_DISP_PBLT_E_TEMPLATE, "交换模板流越过 48 位（ffffffffffc0/96）→ template stream");
  Reg.SwapSize = 48u;
  Reg.Version = RKG_PRESENT_BLT_REG_VERSION_2;
  Reg.Reserved = 48u;
  Reg.SwapVa = 0xFFFFFFFFFF80ull;                  // 转换流派生到 ffffffffffc0，48 字节放得下
  Check(RkgDispCalcPBltRegCheck(&Reg, 1u) == RKG_DISP_PBLT_OK, "第 2 版转换流派生到 48 位末尾（swap ffffffffff80/48）→ 通过");
  Reg.SwapVa = 0xFFFFFFFFFFC0ull;                  // 转换流派生到 1000000000000：越过 48 位
  Check(RkgDispCalcPBltRegCheck(&Reg, 1u) == RKG_DISP_PBLT_E_TEMPLATE, "第 2 版转换流越过 48 位（swap ffffffffffc0/48）→ template stream");
  Reg.SwapVa = 0x201000ull;
  Reg.Version = RKG_PRESENT_BLT_REG_VERSION;
  Reg.Reserved = 0u;
  Reg.SrcFormat = 0u;
  Check(RkgDispCalcPBltRegCheck(&Reg, 1u) == RKG_DISP_PBLT_E_FORMAT, "源格式 0（认不出）→ surface format");
  Reg.SrcFormat = 21u;
  Check(RkgDispCalcPBltRegCheck(NULL, 1u) == 1u, "登记指针为 NULL → missing arguments");

  // 选红蓝交换模板：两族内存序一致用普通模板，不一致用交换模板
  Check(RkgDispCalcPBltSwap(21u, 21u) == RKG_DISP_PBLT_SWAP_NONE && RkgDispCalcPBltSwap(22u, 22u) == RKG_DISP_PBLT_SWAP_NONE &&
        RkgDispCalcPBltSwap(32u, 33u) == RKG_DISP_PBLT_SWAP_NONE,
        "同一族（21/21、22/22、32/33）→ 普通模板");
  Check(RkgDispCalcPBltSwap(21u, 32u) == RKG_DISP_PBLT_SWAP_RB && RkgDispCalcPBltSwap(32u, 22u) == RKG_DISP_PBLT_SWAP_RB &&
        RkgDispCalcPBltSwap(33u, 21u) == RKG_DISP_PBLT_SWAP_RB,
        "跨族（21↔32、32↔22、33↔21）→ 红蓝交换模板");
  Check(RkgDispCalcPBltSwap(21u, 0u) == RKG_DISP_PBLT_SWAP_BAD && RkgDispCalcPBltSwap(0u, 0u) == RKG_DISP_PBLT_SWAP_BAD,
        "有一边不是 32 位 RGB → BAD");
  Check(RkgDispCalcPBltSwap(87u, 22u) == RKG_DISP_PBLT_SWAP_BAD && RkgDispCalcPBltSwap(21u, 88u) == RKG_DISP_PBLT_SWAP_BAD,
        "87 / 88 是 DXGI_FORMAT 的值，分配记录里不会出现 → BAD");
  // 开发板实测：R8G8B8A8_UNORM 后备缓冲（分配记录 fmt 32）交到 DWM 重定向面（fmt 22），内核按"surface format"
  // 拒绝了每一帧（Unigine Valley 1024×768、SimpleSample11 640×480 的 W disp.pblt: reject 行）。应选红蓝交换模板。
  Check(RkgDispCalcPBltSwap(32u, 22u) == RKG_DISP_PBLT_SWAP_RB,
        "开发板实测 src fmt 32 → dst fmt 22（R8G8B8A8 后备缓冲到重定向面）→ 红蓝交换模板");
  // 10 位源：配 10 位目的用普通模板；配 8 位两族都用转换模板（写哪一种字节序由参数块定）
  Check(RkgDispCalcPBltSwap(31u, 31u) == RKG_DISP_PBLT_SWAP_NONE, "10 位→10 位（31/31）→ 普通模板（32 位字原样搬）");
  Check(RkgDispCalcPBltSwap(31u, 21u) == RKG_DISP_PBLT_SWAP_CONV && RkgDispCalcPBltSwap(31u, 22u) == RKG_DISP_PBLT_SWAP_CONV,
        "10 位→8 位 BGRA 族（31→21、31→22）→ 转换模板");
  Check(RkgDispCalcPBltSwap(31u, 32u) == RKG_DISP_PBLT_SWAP_CONV && RkgDispCalcPBltSwap(31u, 33u) == RKG_DISP_PBLT_SWAP_CONV,
        "10 位→8 位 RGBA 族（31→32、31→33）→ 转换模板");
  Check(RkgDispCalcPBltSwap(21u, 31u) == RKG_DISP_PBLT_SWAP_BAD && RkgDispCalcPBltSwap(32u, 31u) == RKG_DISP_PBLT_SWAP_BAD &&
        RkgDispCalcPBltSwap(31u, 0u) == RKG_DISP_PBLT_SWAP_BAD,
        "8 位源配 10 位目的（21→31、32→31）、10 位配认不出的格式 → BAD");
  // 第 2 版登记才带转换模板流：10 位源只有第 2 版能交帧，8 位源两版都能
  Check(RkgDispCalcPBltConvReady(31u, 1u) == 0u && RkgDispCalcPBltConvReady(31u, 2u) == 1u,
        "10 位源：第 1 版登记没有转换模板（ConvReady 0），第 2 版有（1）");
  Check(RkgDispCalcPBltConvReady(21u, 1u) == 1u && RkgDispCalcPBltConvReady(32u, 2u) == 1u,
        "8 位源不需要转换模板：两版登记都就绪");
  // 转换模板流的地址按契约派生：交换流之后按 64 字节对齐（板上 29a00/120 → 29a80）
  {
    RKG_PRESENT_BLT_REG Board;

    memset(&Board, 0, sizeof(Board));
    Board.SwapVa = 0x29a00ull;
    Board.SwapSize = 120u;
    Check(RkgDispCalcPBltConvVa(&Board) == 0x29a80ull, "派生地址：29a00 + align64(120) = 29a80");
    Board.SwapSize = 128u;
    Check(RkgDispCalcPBltConvVa(&Board) == 0x29a80ull, "派生地址：长度已是 64 的倍数时不留空隙（+128）");
    Board.SwapSize = 121u;
    Check(RkgDispCalcPBltConvVa(&Board) == 0x29a80ull, "派生地址：121 也向上取整到 +128");
  }

  // 参数块：板上原值——源与目的矩形 0,0-256,256、子矩形 1 个、源 VA 0x2d000、目的 VA 0x1a3000（两个都在第 1 段）、
  // DMA 缓冲 65536 字节、它的 GPU VA 0x800000010000、私有数据 0 字节。
  // 日志里没有行距、表面宽高与格式，按分配宽度推：行距 1024 = 256 × 4、表面 256×256、格式 21 [推断]。
  // 工作组 64 是登记的设想值（板上还没有用户态登记的规模）[推断]。
  PbltFrame(&F, 0x2d000ull, 0x1a3000ull, 256u, 256u, 1024u, 64u);
  memset(Subs, 0, sizeof(Subs));
  Subs[0].left = 0; Subs[0].top = 0; Subs[0].right = 256; Subs[0].bottom = 256;
  memset(Params, 0, sizeof(Params));
  Reason = 0xFFFFFFFFu;
  Ops = RkgDispCalcPBltParams(&F, Subs, 1u, Params, RKG_DISP_PBLT_OPS_MAX, &Reason);
  Check(Ops == 1u && Reason == RKG_DISP_PBLT_OK, "板上原值 256×256、子矩形 1 个 → 1 块参数块");
  Check(Ops == 1u && Params[0].SrcVa == 0x2d000ull && Params[0].DstVa == 0x1a3000ull,
        "板上原值：源 VA 0x2d000、目的 VA 0x1a3000 原样写进参数块");
  Check(Ops == 1u && Params[0].SrcPitch == 1024u && Params[0].DstPitch == 1024u &&
        Params[0].Width == 256u && Params[0].Height == 256u,
        "板上原值：行距 1024、矩形 256×256");
  Check(Ops == 1u && Params[0].GroupCountX == 1u && Params[0].GroupCountY == 256u &&
        Params[0].GroupCountZ == 1u && Params[0].GroupSize == 64u,
        "板上原值：工作组数 1×256×1（一组 64 个调用 × 4 像素 = 一行 256 像素）");
  Check(Ops == 1u && Params[0].Reserved[0] == RKG_PRESENT_BLT_ORDER_BGRA && Params[0].Reserved[1] == 0ull,
        "参数块 Reserved[0] 写目的字节序（21/21 都是 BGRA 族 → 0）、Reserved[1] 清零");

  // 开发板实测（Unigine Valley 的 D3D11 窗口）：源是 R8G8B8A8_UNORM 后备缓冲，分配记录 1024×768、fmt 32、VA 10200000；
  // 目的是 DWM 重定向面，fmt 22、VA 115ea000；矩形 0,0-1024,768、子矩形 1 个、工作组 64。改正格式值之前这一帧回
  // "surface format"（每帧都被拒，窗口全黑）。行距按宽度推：4096 = 1024 × 4 [推断]。
  PbltFrame(&F, 0x10200000ull, 0x115ea000ull, 1024u, 768u, 4096u, 64u);
  F.Src.Format = 32u;
  F.Dst.Format = 22u;
  memset(Subs, 0, sizeof(Subs));
  Subs[0].left = 0; Subs[0].top = 0; Subs[0].right = 1024; Subs[0].bottom = 768;
  memset(Params, 0, sizeof(Params));
  Reason = 0xFFFFFFFFu;
  Ops = RkgDispCalcPBltParams(&F, Subs, 1u, Params, RKG_DISP_PBLT_OPS_MAX, &Reason);
  Check(Ops == 1u && Reason == RKG_DISP_PBLT_OK && Params[0].SrcVa == 0x10200000ull && Params[0].DstVa == 0x115ea000ull &&
        Params[0].Width == 1024u && Params[0].Height == 768u && Params[0].GroupCountX == 4u &&
        Params[0].GroupCountY == 768u && Params[0].Reserved[0] == RKG_PRESENT_BLT_ORDER_BGRA,
        "开发板实测 src fmt 32 1024×768 → dst fmt 22：1 块参数块、工作组数 4×768×1、目的字节序 BGRA（0）");

  // 1920×1080：行距 7680，X 方向 8 个组
  PbltFrame(&F, 0x10000000ull, 0x20000000ull, 1920u, 1080u, 7680u, 64u);
  memset(Params, 0, sizeof(Params));
  Ops = RkgDispCalcPBltParams(&F, NULL, 0u, Params, RKG_DISP_PBLT_OPS_MAX, &Reason);
  Check(Ops == 1u && Reason == RKG_DISP_PBLT_OK && Params[0].GroupCountX == 8u && Params[0].GroupCountY == 1080u,
        "1920×1080、没有子矩形（整个 DstRect 一块）：工作组数 8×1080×1");
  Check(Ops == 1u && Params[0].SrcPitch == 7680u && Params[0].Width == 1920u && Params[0].Height == 1080u,
        "1920×1080：行距 7680、矩形 1920×1080");

  // 子矩形：源坐标按 SrcRect + (子矩形 − DstRect) 平移，地址按行距与 4 字节像素累加
  PbltFrame(&F, 0x2d000ull, 0x1a3000ull, 256u, 256u, 1024u, 64u);
  memset(Subs, 0, sizeof(Subs));
  Subs[0].left = 0; Subs[0].top = 0; Subs[0].right = 64; Subs[0].bottom = 64;
  Subs[1].left = 64; Subs[1].top = 64; Subs[1].right = 128; Subs[1].bottom = 128;
  memset(Params, 0, sizeof(Params));
  Ops = RkgDispCalcPBltParams(&F, Subs, 2u, Params, RKG_DISP_PBLT_OPS_MAX, &Reason);
  Check(Ops == 2u && Params[0].SrcVa == 0x2d000ull && Params[0].DstVa == 0x1a3000ull,
        "两个子矩形：第一块从两块分配的起点开始");
  Check(Ops == 2u && Params[1].SrcVa == 0x2d000ull + 64ull * 1024ull + 64ull * 4ull &&
        Params[1].DstVa == 0x1a3000ull + 64ull * 1024ull + 64ull * 4ull,
        "两个子矩形：第二块按 (64,64) 偏移（行距 1024 字节、像素 4 字节）");
  Check(Ops == 2u && Params[1].Width == 64u && Params[1].Height == 64u && Params[1].GroupCountX == 1u &&
        Params[1].GroupCountY == 64u,
        "两个子矩形：第二块 64×64、工作组数 1×64×1");

  // 拉伸、矩形越界、子矩形越界、子矩形超上限、输出缓冲不够
  F.DstRect.right = 128; F.DstRect.bottom = 128;         // 源 256×256、目的 128×128
  Check(RkgDispCalcPBltParams(&F, NULL, 0u, Params, RKG_DISP_PBLT_OPS_MAX, &Reason) == 0u && Reason == RKG_DISP_PBLT_E_STRETCH,
        "源 256×256 到目的 128×128（拉伸）→ stretch blt");
  PbltFrame(&F, 0x2d000ull, 0x1a3000ull, 256u, 256u, 1024u, 64u);
  F.SrcRect.right = 257;                                 // 源表面 256 宽，矩形到 257；两个矩形尺寸仍相同
  F.DstRect.right = 257;
  Check(RkgDispCalcPBltParams(&F, NULL, 0u, Params, RKG_DISP_PBLT_OPS_MAX, &Reason) == 0u && Reason == RKG_DISP_PBLT_E_RECT,
        "源矩形与目的矩形都到 257（表面 256 宽，等尺寸）→ present rectangle");
  PbltFrame(&F, 0x2d000ull, 0x1a3000ull, 256u, 256u, 1024u, 64u);
  F.SrcRect.right = 300;                                 // 越界且与目的的宽不等：先报越界
  Check(RkgDispCalcPBltParams(&F, NULL, 0u, Params, RKG_DISP_PBLT_OPS_MAX, &Reason) == 0u && Reason == RKG_DISP_PBLT_E_RECT,
        "源矩形到 300（越界）且比目的宽 → present rectangle，不是 stretch blt");
  PbltFrame(&F, 0x2d000ull, 0x1a3000ull, 256u, 256u, 1024u, 64u);
  memset(Subs, 0, sizeof(Subs));
  Subs[0].left = 0; Subs[0].top = 0; Subs[0].right = 256; Subs[0].bottom = 257;
  Check(RkgDispCalcPBltParams(&F, Subs, 1u, Params, RKG_DISP_PBLT_OPS_MAX, &Reason) == 0u &&
        Reason == RKG_DISP_PBLT_E_SUBRECT,
        "子矩形越出 DstRect（bottom 257）→ subrect outside the destination rectangle");
  for (i = 0; i < 7u; i++) {
    Subs[i].left = 0; Subs[i].top = 0; Subs[i].right = 64; Subs[i].bottom = 64;
  }
  Check(RkgDispCalcPBltParams(&F, Subs, 7u, Params, RKG_DISP_PBLT_OPS_MAX, &Reason) == 0u && Reason == RKG_DISP_PBLT_E_OPS,
        "子矩形 7 个（上限 6）→ too many subrects");
  Check(RkgDispCalcPBltParams(&F, Subs, 1u, Params, 0u, &Reason) == 0u && Reason == RKG_DISP_PBLT_E_OPS,
        "输出缓冲放不下 1 块（OutMax 0）→ too many subrects");
  Check(RkgDispCalcPBltParams(&F, NULL, 1u, Params, RKG_DISP_PBLT_OPS_MAX, &Reason) == 0u &&
        Reason == RKG_DISP_PBLT_E_SUBRECT,
        "子矩形个数 1 但表指针为 NULL → subrect outside the destination rectangle");

  // 表面：地址、宽高、行距、格式、工作组尺寸
  PbltFrame(&F, 0x2d000ull, 0x1a3000ull, 256u, 256u, 1024u, 64u);
  F.Src.Va = 0ull;
  Check(RkgDispCalcPBltParams(&F, NULL, 0u, Params, RKG_DISP_PBLT_OPS_MAX, &Reason) == 0u &&
        Reason == RKG_DISP_PBLT_E_ADDRESS, "源表面地址为 0 → surface address");
  PbltFrame(&F, 0x2d000ull, 0x1a3000ull, 256u, 256u, 1024u, 64u);
  F.Dst.Width = 0u;
  Check(RkgDispCalcPBltParams(&F, NULL, 0u, Params, RKG_DISP_PBLT_OPS_MAX, &Reason) == 0u &&
        Reason == RKG_DISP_PBLT_E_GEOMETRY, "目的表面宽为 0 → surface geometry");
  PbltFrame(&F, 0x2d000ull, 0x1a3000ull, 256u, 256u, 1024u, 64u);
  F.Src.Pitch = 1020u;
  Check(RkgDispCalcPBltParams(&F, NULL, 0u, Params, RKG_DISP_PBLT_OPS_MAX, &Reason) == 0u &&
        Reason == RKG_DISP_PBLT_E_PITCH, "源行距 1020 装不下一行（256 × 4 = 1024）→ surface pitch");
  PbltFrame(&F, 0x2d000ull, 0x1a3000ull, 256u, 256u, 1024u, 64u);
  F.Dst.Format = 0u;
  Check(RkgDispCalcPBltParams(&F, NULL, 0u, Params, RKG_DISP_PBLT_OPS_MAX, &Reason) == 0u &&
        Reason == RKG_DISP_PBLT_E_FORMAT, "目的格式 0 → surface format");
  PbltFrame(&F, 0x2d000ull, 0x1a3000ull, 256u, 256u, 1024u, 0u);
  Check(RkgDispCalcPBltParams(&F, NULL, 0u, Params, RKG_DISP_PBLT_OPS_MAX, &Reason) == 0u &&
        Reason == RKG_DISP_PBLT_E_GROUP, "工作组尺寸 0 → workgroup size");
  Check(RkgDispCalcPBltParams(NULL, NULL, 0u, Params, RKG_DISP_PBLT_OPS_MAX, &Reason) == 0u &&
        Reason == 1u, "帧指针为 NULL → missing arguments");

  // 单条编码：参数与模板分用 92:93 和 16:17，长度仍放 94。0x100 只是这个纯函数用例的块内偏移。
  // 寄存器 92 / 94 由 CSIF 算出，16:17 是共享契约里的 SPD_0 对。
  memset(Instrs, 0, sizeof(Instrs));
  Reason = 0xFFFFFFFFu;
  Check(RkgDispCalcPBltCall(0x800000010100ull, 0x163980ull, 48u, 92u, 16u, 94u,
                            Instrs, 4u, &Reason) == 4u && Reason == RKG_DISP_PBLT_OK,
        "encoder: parameter and template addresses produce four instructions");
  Check((Instrs[0] >> 56) == 1ull && ((Instrs[0] >> 48) & 0xFFull) == 92ull &&
        (Instrs[0] & 0xFFFFFFFFFFFFull) == 0x800000010100ull,
        "instruction 0: MOV48 r92:r93, parameter GPU VA");
  Check((Instrs[1] >> 56) == 1ull && ((Instrs[1] >> 48) & 0xFFull) == 16ull &&
        (Instrs[1] & 0xFFFFFFFFFFFFull) == 0x163980ull,
        "instruction 1: MOV48 r16:r17, template GPU VA");
  Check((Instrs[2] >> 56) == 2ull && ((Instrs[2] >> 48) & 0xFFull) == 94ull && (Instrs[2] & 0xFFFFFFFFull) == 48ull,
        "instruction 2: MOV32 r94, template byte length");
  Check((Instrs[3] >> 56) == 32ull && ((Instrs[3] >> 40) & 0xFFull) == 16ull &&
        ((Instrs[3] >> 32) & 0xFFull) == 94ull && (Instrs[3] & 0xFFFFFFFFull) == 0ull,
        "instruction 3: CALL r16:r17, r94 with zero reserved bits");
  {
    // 模板目标、长度与 CALL 跟环序言共用编码；这里让环序言使用同一组寄存器与输入。
    JS_PARAMS JP;
    CSF_U64   Ring[16];

    memset(&JP, 0, sizeof(JP));
    JP.AddrReg = 16ull;
    JP.ValReg = 94ull;
    JP.CsStart = 0x163980ull;
    JP.CsSize = 48u;
    JP.WaitAllMask = 0xFFu;
    JsPrepare(&JP, Ring);
    Check(Instrs[1] == Ring[2] && Instrs[2] == Ring[3] && Instrs[3] == Ring[5],
          "template MOV48, MOV32, and CALL match the jobseq encodings bit for bit");
  }
  Instrs[0] = 0xAAAAAAAAAAAAAAAAull;
  Instrs[1] = 0xAAAAAAAAAAAAAAAAull;
  Instrs[2] = 0xAAAAAAAAAAAAAAAAull;
  Instrs[3] = 0xAAAAAAAAAAAAAAAAull;
  Check(RkgDispCalcPBltCall(0x800000010100ull, 0x163980ull, 48u, 92u, 16u, 94u,
                            Instrs, 3u, &Reason) == 0u && Reason == RKG_DISP_PBLT_E_CALL_OUT &&
        Instrs[0] == 0xAAAAAAAAAAAAAAAAull && Instrs[1] == 0xAAAAAAAAAAAAAAAAull &&
        Instrs[2] == 0xAAAAAAAAAAAAAAAAull && Instrs[3] == 0xAAAAAAAAAAAAAAAAull,
        "encoder: three output slots reject four instructions without partial writes");
  Check(RkgDispCalcPBltCall(0x800000010100ull, 0x163980ull, 48u, 92u, 16u, 94u,
                            NULL, 4u, &Reason) == 0u && Reason == RKG_DISP_PBLT_E_CALL_OUT,
        "encoder: null output rejects with instruction output buffer");
  Check(RkgDispCalcPBltCall(0ull, 0x163980ull, 48u, 92u, 16u, 94u, Instrs, 4u, &Reason) == 0u &&
        Reason == RKG_DISP_PBLT_E_CALL_ADDR, "encoder: zero parameter address rejects");
  Check(RkgDispCalcPBltCall(0x1000000000000ull, 0x163980ull, 48u, 92u, 16u, 94u,
                            Instrs, 4u, &Reason) == 0u && Reason == RKG_DISP_PBLT_E_CALL_ADDR,
        "encoder: parameter address above 48 bits rejects");
  Check(RkgDispCalcPBltCall(0x800000010100ull, 0ull, 48u, 92u, 16u, 94u, Instrs, 4u, &Reason) == 0u &&
        Reason == RKG_DISP_PBLT_E_TEMPLATE, "encoder: zero template address rejects");
  Check(RkgDispCalcPBltCall(0x800000010100ull, 0x1000000000000ull, 48u, 92u, 16u, 94u,
                            Instrs, 4u, &Reason) == 0u && Reason == RKG_DISP_PBLT_E_TEMPLATE,
        "encoder: template address above 48 bits rejects");
  Check(RkgDispCalcPBltCall(0x800000010100ull, 0x163980ull, 0u, 92u, 16u, 94u,
                            Instrs, 4u, &Reason) == 0u && Reason == RKG_DISP_PBLT_E_TEMPLATE,
        "encoder: zero template length rejects");
  Check(RkgDispCalcPBltCall(0x800000010100ull, 0x163980ull, RKG_PRESENT_BLT_TEMPLATE_MAX + 1u, 92u, 16u, 94u,
                            Instrs, 4u, &Reason) == 0u && Reason == RKG_DISP_PBLT_E_TEMPLATE,
        "encoder: template length above 4096 rejects");
  Check(RkgDispCalcPBltCall(0x800000010100ull, 0x163980ull, 48u, 256u, 16u, 94u,
                            Instrs, 4u, &Reason) == 0u && Reason == RKG_DISP_PBLT_E_CALL_REGS,
        "encoder: parameter register above 8 bits rejects");
  Check(RkgDispCalcPBltCall(0x800000010100ull, 0x163980ull, 48u, 92u, 255u, 94u,
                            Instrs, 4u, &Reason) == 0u && Reason == RKG_DISP_PBLT_E_CALL_REGS,
        "encoder: target register pair 255:256 rejects");
  Check(RkgDispCalcPBltCall(0x800000010100ull, 0x163980ull, 48u, 92u, 16u, 300u,
                            Instrs, 4u, &Reason) == 0u && Reason == RKG_DISP_PBLT_E_CALL_REGS,
        "encoder: length register above 8 bits rejects");
  Check(RkgDispCalcPBltCall(0x800000010100ull, 0x163980ull, 48u, 92u, 91u, 94u,
                            Instrs, 4u, &Reason) == 0u && Reason == RKG_DISP_PBLT_E_CALL_REGS,
        "encoder: overlapping parameter and target pairs reject");
  Check(RkgDispCalcPBltCall(0x800000010100ull, 0x163980ull, 48u, 92u, 16u, 17u,
                            Instrs, 4u, &Reason) == 0u && Reason == RKG_DISP_PBLT_E_CALL_REGS,
        "encoder: length register overlapping the target pair rejects");
  Check(RkgDispCalcPBltCall(0x800000010100ull, 0x163980ull, 48u, 92u, 16u, 94u,
                            Instrs, 4u, NULL) == 4u,
        "encoder: a null reason pointer is accepted");
  {
    uint32_t StreamBytes = 0xFFFFFFFFu;

    Check(RkgDispCalcPBltLayout(1u, &StreamBytes) == 104u && StreamBytes == 40u,
          "layout: one subrect has a 40-byte stream (REQ_RESOURCE + 4 instructions) and a 104-byte DMA footprint");
    Check(RkgDispCalcPBltLayout(6u, &StreamBytes) == 584u && StreamBytes == 200u,
          "layout: six subrects have a 200-byte stream and a 584-byte DMA footprint");
    Check(RkgDispCalcPBltLayout(0u, &StreamBytes) == 0u && StreamBytes == 0u &&
          RkgDispCalcPBltLayout(7u, &StreamBytes) == 0u && StreamBytes == 0u &&
          RkgDispCalcPBltLayout(1u, NULL) == 0u,
          "layout: zero, seven, and a null output reject");
  }

  {
// 板上 1080p 会话登记的普通模板是 0x163980+120，DMA 从 0x800000010000 开始。
    uint64_t Dma[HT_PBLT_DMA_MAX_BYTES / 8u];
    uint64_t Before;
    uint32_t StreamSize = 0u;
    uint32_t DmaAdvance = 0u;
    uint32_t TotalBytes = 0u;
    uint32_t TooSmall;
    int Built;

    PbltFrame(&F, 0x10000000ull, 0x20000000ull, 1920u, 1080u, 7680u, 64u);
    Ops = RkgDispCalcPBltParams(&F, NULL, 0u, Params, RKG_DISP_PBLT_OPS_MAX, &Reason);
    Built = PbltBuildDma(0x800000010000ull, 0x163980ull, 120u, Params, Ops, Dma, sizeof(Dma),
                         &StreamSize, &DmaAdvance, &TotalBytes);
    Check(Ops == 1u && Built != 0, "one-subrect board stream: build the complete DMA buffer");
    if (Built != 0) {
      PbltCheckDma("one-subrect", 0x800000010000ull, 0x163980ull, 120u, Params, Ops, Dma,
                   StreamSize, DmaAdvance, TotalBytes);
    }

    // 开发板实测（D3D9On12，PanVK 的 D3D12 用户态驱动登记）：`disp.pblt: copy #1 ok ops 1 bytes 32 dma
    // 800000010000+96 stream 800000010040 template 1fffc3700+144 (plain) queue 0 group 64`。这一帧的指令区只有
    // 四条指令，登记的 0 号队列没有申请计算资源，模板流的 RUN_COMPUTE 不执行，记录一直不完成。因此指令区开头写一条
    // REQ_RESOURCE：执行范围 40 字节、仍从 800000010040 起，pDmaBuffer 前移 104。256×256 的窗口取自探针的
    // `clear_red: 256x256`；源与目的 VA 是设想值（日志里没有）。
    PbltFrame(&F, 0x2d000ull, 0x1a3000ull, 256u, 256u, 1024u, 64u);
    Ops = RkgDispCalcPBltParams(&F, NULL, 0u, Params, RKG_DISP_PBLT_OPS_MAX, &Reason);
    PbltFrame(&F, 0x10000000ull, 0x20000000ull, 1920u, 1080u, 7680u, 64u);   // 下面的六块用例沿用 1080p 的帧
    Built = PbltBuildDma(0x800000010000ull, 0x1fffc3700ull, 144u, Params, Ops, Dma, sizeof(Dma),
                         &StreamSize, &DmaAdvance, &TotalBytes);
    Check(Ops == 1u && Built != 0 && StreamSize == 40u && DmaAdvance == 104u &&
          0x800000010000ull + (TotalBytes - StreamSize) == 0x800000010040ull,
          "开发板实测的 D3D9On12 帧：一块参数块，执行范围 800000010040+%u，pDmaBuffer 前移 %u", StreamSize, DmaAdvance);
    if (Built != 0) {
      PbltCheckDma("d3d9on12-board", 0x800000010000ull, 0x1fffc3700ull, 144u, Params, Ops, Dma,
                   StreamSize, DmaAdvance, TotalBytes);
    }

    for (i = 0; i < 6u; i++) {
      Subs[i].left = (int32_t)(i * 64u);
      Subs[i].top = 0;
      Subs[i].right = (int32_t)((i + 1u) * 64u);
      Subs[i].bottom = 64;
    }
    Ops = RkgDispCalcPBltParams(&F, Subs, 6u, Params, RKG_DISP_PBLT_OPS_MAX, &Reason);
    Built = PbltBuildDma(0x800000010000ull, 0x163980ull, 120u, Params, Ops, Dma, sizeof(Dma),
                         &StreamSize, &DmaAdvance, &TotalBytes);
    Check(Ops == 6u && Built != 0, "six-subrect stream: build the complete DMA buffer");
    if (Built != 0) {
      PbltCheckDma("six-subrect", 0x800000010000ull, 0x163980ull, 120u, Params, Ops, Dma,
                   StreamSize, DmaAdvance, TotalBytes);
      Check(PbltBuildDma(0x800000010000ull, 0x163980ull, 120u, Params, Ops, Dma, TotalBytes,
                         &StreamSize, &DmaAdvance, &TotalBytes) != 0,
            "six-subrect stream: exact DmaSize holds the complete instruction and parameter footprint");
      TooSmall = TotalBytes - 1u;
      StreamSize = 0xDEADBEEFu;
      DmaAdvance = 0xDEADBEEFu;
      TotalBytes = 0xDEADBEEFu;
      Before = Dma[0];
      Check(PbltBuildDma(0x800000010000ull, 0x163980ull, 120u, Params, Ops, Dma, TooSmall,
                         &StreamSize, &DmaAdvance, &TotalBytes) == 0 &&
            StreamSize == 0xDEADBEEFu && DmaAdvance == 0xDEADBEEFu && TotalBytes == 0xDEADBEEFu && Dma[0] == Before,
            "six-subrect stream: DmaSize one byte below the footprint rejects without output or pointer advance");
      StreamSize = 0xDEADBEEFu;
      Reason = RKG_DISP_PBLT_OK;
      Check(RkgDispCalcPBltStream(0xFFFFFFFFFFFFFFC0ull, 0x163980ull, 120u, 92u, 16u, 94u,
                                  Params, Ops, Dma, sizeof(Dma), &StreamSize, &Reason) == 0u &&
            Reason == RKG_DISP_PBLT_E_CALL_ADDR && StreamSize == 0xDEADBEEFu && Dma[0] == Before,
            "stream: a wrapping 64-bit DMA base rejects before writing output or StreamSize");
      StreamSize = 0xDEADBEEFu;
      Reason = RKG_DISP_PBLT_OK;
      Check(RkgDispCalcPBltStream(0x0000FFFFFFFFFFC0ull, 0x163980ull, 120u, 92u, 16u, 94u,
                                  Params, Ops, Dma, sizeof(Dma), &StreamSize, &Reason) == 0u &&
            Reason == RKG_DISP_PBLT_E_CALL_ADDR && StreamSize == 0xDEADBEEFu && Dma[0] == Before,
            "stream: a parameter tail crossing the 48-bit limit rejects without wrapping");
    }
  }

  {
    // 10 位色深帧：源 31（A2B10G10R10）配 8 位目的走转换模板——模板地址按第 2 版契约从登记派生
    // （板上交换流 29a00/120 → 转换流 29a80/120 [推断：第 2 版登记的设想布局，对齐 64]），配 10 位目的走普通模板。
    // 解释器核 CALL 的目标与长度：转换帧的 CALL 必须指到派生出的转换模板流。
    RKG_PRESENT_BLT_REG Board;
    uint64_t Dma[HT_PBLT_DMA_MAX_BYTES / 8u];
    uint64_t ConvVa;
    uint32_t StreamSize = 0u;
    uint32_t DmaAdvance = 0u;
    uint32_t TotalBytes = 0u;
    int Built;

    memset(&Board, 0, sizeof(Board));
    Board.Magic = RKG_PRESENT_BLT_REG_MAGIC;
    Board.Version = RKG_PRESENT_BLT_REG_VERSION_2;
    Board.SrcFormat = 31u;
    Board.GroupSize = 64u;
    Board.QueueIndex = 0u;
    Board.TemplateSize = 120u;
    Board.SwapSize = 120u;
    Board.Reserved = 120u;
    Board.TemplateVa = 0x29980ull;
    Board.SwapVa = 0x29a00ull;
    ConvVa = RkgDispCalcPBltConvVa(&Board);
    Check(RkgDispCalcPBltRegCheck(&Board, 1u) == RKG_DISP_PBLT_OK && ConvVa == 0x29a80ull,
          "10 位源的第 2 版登记通过，转换模板流派生地址 29a80");
    Check(RkgDispCalcPBltConvReady(31u, Board.Version) == 1u,
          "登记核对之后，10 位源对这份登记就绪（不会选错模板）");

    // 10 位→8 位 BGRA：参数块带字节序 0，CALL 指向转换模板流
    PbltFrame(&F, 0x2d000ull, 0x1a3000ull, 256u, 256u, 1024u, 64u);
    F.Src.Format = 31u;
    Ops = RkgDispCalcPBltParams(&F, NULL, 0u, Params, RKG_DISP_PBLT_OPS_MAX, &Reason);
    Check(Ops == 1u && Reason == RKG_DISP_PBLT_OK && Params[0].Reserved[0] == RKG_PRESENT_BLT_ORDER_BGRA,
          "10 位→BGRA：一块参数块，Reserved[0] = 0（B,G,R,A 字节序）");
    Built = PbltBuildDma(0x800000010000ull, ConvVa, Board.Reserved, Params, Ops, Dma, sizeof(Dma),
                         &StreamSize, &DmaAdvance, &TotalBytes);
    Check(Ops == 1u && Built != 0, "10 位→BGRA：整帧 DMA 生成");
    if (Built != 0) {
      PbltCheckDma("10bit-to-bgra", 0x800000010000ull, ConvVa, Board.Reserved, Params, Ops, Dma,
                   StreamSize, DmaAdvance, TotalBytes);
    }

    // 10 位→8 位 RGBA：同一份转换模板，只有参数块的字节序变 1
    PbltFrame(&F, 0x2d000ull, 0x1a3000ull, 256u, 256u, 1024u, 64u);
    F.Src.Format = 31u;
    F.Dst.Format = 32u;
    Ops = RkgDispCalcPBltParams(&F, NULL, 0u, Params, RKG_DISP_PBLT_OPS_MAX, &Reason);
    Check(Ops == 1u && Reason == RKG_DISP_PBLT_OK && Params[0].Reserved[0] == RKG_PRESENT_BLT_ORDER_RGBA,
          "10 位→RGBA：Reserved[0] = 1（R,G,B,A 字节序），模板流不变");
    Built = PbltBuildDma(0x800000010000ull, ConvVa, Board.Reserved, Params, Ops, Dma, sizeof(Dma),
                         &StreamSize, &DmaAdvance, &TotalBytes);
    Check(Ops == 1u && Built != 0, "10 位→RGBA：整帧 DMA 生成");
    if (Built != 0) {
      PbltCheckDma("10bit-to-rgba", 0x800000010000ull, ConvVa, Board.Reserved, Params, Ops, Dma,
                   StreamSize, DmaAdvance, TotalBytes);
    }

    // 10 位→10 位：普通模板（CALL 指向登记的 TemplateVa），参数块字节序写 0（模板不读）
    PbltFrame(&F, 0x2d000ull, 0x1a3000ull, 256u, 256u, 1024u, 64u);
    F.Src.Format = 31u;
    F.Dst.Format = 31u;
    Ops = RkgDispCalcPBltParams(&F, NULL, 0u, Params, RKG_DISP_PBLT_OPS_MAX, &Reason);
    Check(Ops == 1u && Reason == RKG_DISP_PBLT_OK && Params[0].Reserved[0] == RKG_PRESENT_BLT_ORDER_BGRA,
          "10 位→10 位：一块参数块，Reserved[0] = 0（普通模板不读这一项）");
    Built = PbltBuildDma(0x800000010000ull, Board.TemplateVa, Board.TemplateSize, Params, Ops, Dma, sizeof(Dma),
                         &StreamSize, &DmaAdvance, &TotalBytes);
    Check(Ops == 1u && Built != 0, "10 位→10 位：整帧 DMA 生成");
    if (Built != 0) {
      PbltCheckDma("10bit-to-10bit", 0x800000010000ull, Board.TemplateVa, Board.TemplateSize, Params, Ops, Dma,
                   StreamSize, DmaAdvance, TotalBytes);
    }
    // 只有第 1 版登记（板上原值）却来了 10 位源：就绪检查不通过，帧走不到选模板
    Board.Version = RKG_PRESENT_BLT_REG_VERSION;
    Check(RkgDispCalcPBltConvReady(31u, Board.Version) == 0u &&
          RkgDispCalcPBltConvReady(21u, Board.Version) == 1u,
          "同一份登记改成第 1 版：10 位源不就绪（拒帧），8 位源照旧就绪");
  }

  // 原因串：日志用英文，未知码给 unknown
  Check(strcmp(RkgDispCalcPBltReasonName(RKG_DISP_PBLT_OK), "ok") == 0 &&
        strcmp(RkgDispCalcPBltReasonName(RKG_DISP_PBLT_E_MAGIC), "registration magic") == 0 &&
        strcmp(RkgDispCalcPBltReasonName(RKG_DISP_PBLT_E_STRETCH), "stretch blt") == 0,
        "原因串：ok / registration magic / stretch blt");
  Check(strcmp(RkgDispCalcPBltReasonName(99u), "unknown") == 0, "未知原因码 → unknown");
  {
    // 登记拒绝行里的字段名（escape.c 的 0xC41）：第 2 版缺转换模板流长度（Reserved 0）判 E_TEMPLATE，字段名要带 Reserved。
    // 模板地址取上面 10 位一组用过的值（交换流 29a00/120 是开发板实测），源格式 21、工作组 64，只缺 Reserved。
    RKG_PRESENT_BLT_REG V2;
    uint32_t            Chk;

    memset(&V2, 0, sizeof(V2));
    V2.Magic = RKG_PRESENT_BLT_REG_MAGIC;
    V2.Version = RKG_PRESENT_BLT_REG_VERSION_2;
    V2.SrcFormat = 21u;
    V2.GroupSize = 64u;
    V2.TemplateVa = 0x29980ull;
    V2.TemplateSize = 120u;
    V2.SwapVa = 0x29a00ull;
    V2.SwapSize = 120u;
    Chk = RkgDispCalcPBltRegCheck(&V2, 1u);
    Check(Chk == RKG_DISP_PBLT_E_TEMPLATE && strstr(RkgDispCalcPBltRegField(Chk), "Reserved") != NULL &&
          strstr(RkgDispCalcPBltRegField(Chk), "SwapSize") != NULL,
          "第 2 版登记 Reserved 0 → E_TEMPLATE，字段名写出 Reserved（原因 %u，字段 %s）", Chk, RkgDispCalcPBltRegField(Chk));
    Check(strcmp(RkgDispCalcPBltRegField(RKG_DISP_PBLT_E_MAGIC), "Magic") == 0 &&
          strcmp(RkgDispCalcPBltRegField(RKG_DISP_PBLT_E_VERSION), "Version") == 0 &&
          strcmp(RkgDispCalcPBltRegField(RKG_DISP_PBLT_E_FLAGS), "Flags") == 0 &&
          strcmp(RkgDispCalcPBltRegField(RKG_DISP_PBLT_E_QUEUE), "QueueIndex") == 0 &&
          strcmp(RkgDispCalcPBltRegField(RKG_DISP_PBLT_E_GROUP), "GroupSize") == 0 &&
          strcmp(RkgDispCalcPBltRegField(RKG_DISP_PBLT_E_FORMAT), "SrcFormat") == 0 &&
          strcmp(RkgDispCalcPBltRegField(1u), "?") != 0,
          "登记核对能回的八个原因码都有字段名");
    Check(strcmp(RkgDispCalcPBltRegField(RKG_DISP_PBLT_E_STRETCH), "?") == 0 && strcmp(RkgDispCalcPBltRegField(99u), "?") == 0,
          "不是登记核对的原因码（拉伸、越界值）→ \"?\"");
  }
  Check(strcmp(RkgDispCalcPBltReasonName(RKG_DISP_PBLT_E_QUEUE), RkgDispCalcPBltReasonName(RKG_DISP_PBLT_E_QUEUE)) == 0 &&
        RkgDispCalcPBltReasonName(RKG_DISP_PBLT_E_SUBRECT)[0] != '\0' &&
        RkgDispCalcPBltReasonName(RKG_DISP_PBLT_E_OPS)[0] != '\0' &&
        RkgDispCalcPBltReasonName(RKG_DISP_PBLT_E_FLAGS)[0] != '\0',
        "队列号、子矩形、子矩形个数、标志四个原因串都非空");
  Check(strcmp(RkgDispCalcPBltReasonName(RKG_DISP_PBLT_E_CALL_OUT), "instruction output buffer") == 0 &&
        strcmp(RkgDispCalcPBltReasonName(RKG_DISP_PBLT_E_CALL_ADDR), "parameter block address") == 0 &&
        strcmp(RkgDispCalcPBltReasonName(RKG_DISP_PBLT_E_CALL_REGS), "instruction registers") == 0,
        "命令行三条拒绝的原因串：instruction output buffer / parameter block address / instruction registers");
  // 交换码取 0x100 起：换成 1 / 2 时会和 missing arguments、registration magic 撞串
  Check(strcmp(RkgDispCalcPBltReasonName(RKG_DISP_PBLT_SWAP_NONE), "plain copy template") == 0 &&
        strcmp(RkgDispCalcPBltReasonName(RKG_DISP_PBLT_SWAP_RB), "red-blue swap copy template") == 0 &&
        strcmp(RkgDispCalcPBltReasonName(RKG_DISP_PBLT_SWAP_BAD), "copy template surface format") == 0 &&
        strcmp(RkgDispCalcPBltReasonName(RKG_DISP_PBLT_SWAP_CONV), "10-bit conversion copy template") == 0,
        "原因串：四个交换码各有自己的串");
  Check(strcmp(RkgDispCalcPBltReasonName(RKG_DISP_PBLT_E_CONV),
               "no 10-bit conversion template in the version-1 registration") == 0,
        "原因串：第 1 版登记遇到 10 位源 → no 10-bit conversion template …");
  Check(strcmp(RkgDispCalcPBltReasonName(RKG_DISP_PBLT_SWAP_RB), RkgDispCalcPBltReasonName(1u)) != 0 &&
        strcmp(RkgDispCalcPBltReasonName(RKG_DISP_PBLT_SWAP_BAD), RkgDispCalcPBltReasonName(2u)) != 0 &&
        strcmp(RkgDispCalcPBltReasonName(RKG_DISP_PBLT_E_CONV), RkgDispCalcPBltReasonName(3u)) != 0 &&
        RKG_DISP_PBLT_SWAP_NONE >= 0x100u,
        "交换码 0x101 / 0x102 与拒绝码 1 / 2 不再同值，ReasonName(Swap(...)) 不打错串");
}

// =====================================================================================================================
// KMD-UAPI-SPRIV submitclass
//   提交路径按 RkgDispCalcSubmitClass 把普通上下文的包分成四类。输入取板上的原值：
//   * dwm 的 Present 空包：提交标志 0x2（Present）、DmaBufferSize 0、UMD 段 0、私有数据 336 字节，头是 GDI 的 'DBLT'
//     记录（不是 RKG_SUB_PRIV）；
//   * 用户态普通提交：提交标志 0、DMA 464 字节、私有数据 KMD 与 UMD 都是 336、头 'SKGR' 版本 1 标志 0
//   * 内核写的呈现记录：Present 标志、有 DMA、UMD 段 0、头 'SKGR' 版本 1 标志 0x0002（RKG_SUB_F_PRESENT_BLT）。
//     Present 时内核把这份结构写在私有数据缓冲开头，提交时 UMD 段为 0，所以长度取 KMD 段。
// =====================================================================================================================



#define HT_SUB_DBLT    0x544C4244u   // 'DBLT'，GDI 空包的头，与板上 head 00000150544c4244 的低 4 字节一致

// 一份头为 'SKGR'、版本 1、KMD 段 336 字节的包；DMA 大小与 UMD 段由调用方给
static void
HtSubPacket (RKG_DISP_SUB_PACKET *P, uint32_t PresentLike, uint32_t DmaSize, uint32_t UmdSize)
{
  memset(P, 0, sizeof(*P));
  P->PresentLike = PresentLike;
  P->DmaSize     = DmaSize;
  P->KmdSize     = 336u;
  P->UmdSize     = UmdSize;
  P->PrivMagic   = RKG_SUB_PRIV_MAGIC;
  P->PrivVersion = 1u;
}

void
TestSubmitClass (void)
{
  RKG_DISP_SUB_PACKET P;
  uint32_t      Reason;

  Section("KMD-UAPI-SPRIV submitclass");

  Check(sizeof(RKG_DISP_SUB_PACKET) == 32u, "分类输入 8 个 32 位字段，共 32 字节");
  Check(RKG_DISP_SUB_NULL == 0u && RKG_DISP_SUB_USER == 1u && RKG_DISP_SUB_PBLT == 2u && RKG_DISP_SUB_REJECT == 3u,
        "四类：0 空包、1 普通提交、2 呈现记录、3 分类即拒绝");

  // dwm 的 Present 空包（板上原值）：Present 标志、没有 DMA、UMD 段 0、头是 'DBLT' → 空包
  memset(&P, 0, sizeof(P));
  P.PresentLike = 1u;
  P.KmdSize     = 336u;
  P.PrivMagic   = HT_SUB_DBLT;
  P.PrivVersion = 0x0150u;               // 板上 head 00000150544c4244 的偏移 4～5
  Reason = 0xFFFFFFFFu;
  Check(RkgDispCalcSubmitClass(&P, &Reason) == RKG_DISP_SUB_NULL && Reason == RKG_DISP_SUB_R_OK,
        "dwm 的 Present 空包（flags 0x2、dma 0、umd 0、头 'DBLT'）→ 空包");

  // 用户态普通提交（板上原值）：没有 Present 标志、DMA 464、KMD 与 UMD 都 336、头 'SKGR' → 普通提交
  memset(&P, 0, sizeof(P));
  P.DmaSize = 464u; P.KmdSize = 336u; P.UmdSize = 336u;
  P.PrivMagic = RKG_SUB_PRIV_MAGIC; P.PrivVersion = 1u;
  Check(RkgDispCalcSubmitClass(&P, &Reason) == RKG_DISP_SUB_USER,
        "用户态普通提交（flags 0、dma 464、umd 336、头 'SKGR'）→ 普通提交");

  // 内核写的呈现记录：Present 标志、有 DMA、UMD 段 0、头 'SKGR' 带 0x0002 → 呈现记录
  HtSubPacket(&P, 1u, 528u, 0u);
  P.PrivFlags = 0x0002u;
  Check(RkgDispCalcSubmitClass(&P, &Reason) == RKG_DISP_SUB_PBLT && Reason == RKG_DISP_SUB_R_OK,
        "呈现记录（dma 528、umd 0、'SKGR' 版本 1 标志 0x0002）→ 呈现记录");
  P.DmaSize = 88u;                       // 一个子矩形的最小记录
  Check(RkgDispCalcSubmitClass(&P, &Reason) == RKG_DISP_SUB_PBLT, "一个子矩形的记录（dma 88）→ 呈现记录");

  // 魔数对但标志不对
  P.DmaSize   = 528u;
  P.PrivFlags = 0x0006u;                 // 新标志 + 未知位 0x0004
  Check(RkgDispCalcSubmitClass(&P, &Reason) == RKG_DISP_SUB_REJECT && Reason == RKG_DISP_SUB_R_FLAGS,
        "魔数对、标志带未知位（0x0006）→ 拒绝，原因 flags");
  P.PrivFlags = 0x0000u;                 // 魔数对，但没有新标志
  Check(RkgDispCalcSubmitClass(&P, &Reason) == RKG_DISP_SUB_NULL, "魔数对、没有新标志（0x0000）→ 不当记录，按空包");
  P.PrivFlags = 0x0001u;                 // 只有空流同步位
  Check(RkgDispCalcSubmitClass(&P, &Reason) == RKG_DISP_SUB_NULL, "魔数对、只有空流同步位（0x0001）→ 不当记录，按空包");

  // 空包标志与新标志同时置
  P.PrivFlags = 0x0003u;
  Check(RkgDispCalcSubmitClass(&P, &Reason) == RKG_DISP_SUB_REJECT && Reason == RKG_DISP_SUB_R_EMPTY,
        "空流同步位与新标志同时置（0x0003）→ 拒绝，原因 empty sync");

  // 版本不符
  P.PrivFlags   = 0x0002u;
  P.PrivVersion = 2u;
  Check(RkgDispCalcSubmitClass(&P, &Reason) == RKG_DISP_SUB_REJECT && Reason == RKG_DISP_SUB_R_VERSION,
        "记录版本 2 → 拒绝，原因 record version");
  P.PrivVersion = 1u;

  // 头读不全、魔数不对、带 UMD 段：都不是记录
  P.KmdSize = 8u;
  Check(RkgDispCalcSubmitClass(&P, &Reason) == RKG_DISP_SUB_NULL, "私有数据只有 8 字节（头读不全）→ 按空包");
  P.KmdSize   = 336u;
  P.PrivMagic = HT_SUB_DBLT;
  Check(RkgDispCalcSubmitClass(&P, &Reason) == RKG_DISP_SUB_NULL, "魔数不是 'SKGR' → 按空包");
  HtSubPacket(&P, 1u, 528u, 336u);
  P.PrivFlags = 0x0002u;
  Check(RkgDispCalcSubmitClass(&P, &Reason) == RKG_DISP_SUB_USER,
        "带 Present 标志但 UMD 段非 0 → 照旧交给私有数据校验（分类为普通提交）");

  // 旧规则里的空包：加这一节之前的分支一条不改
  HtSubPacket(&P, 0u, 0u, 0u);
  Check(RkgDispCalcSubmitClass(&P, &Reason) == RKG_DISP_SUB_NULL, "DMA 与 UMD 段都为 0（没有 Present 标志）→ 空包");
  HtSubPacket(&P, 0u, 4096u, 0u);
  P.ContextSwitch = 1u;
  Check(RkgDispCalcSubmitClass(&P, &Reason) == RKG_DISP_SUB_NULL, "ContextSwitch 包（有 DMA 4096）→ 空包");
  HtSubPacket(&P, 0u, 0u, 336u);
  Check(RkgDispCalcSubmitClass(&P, &Reason) == RKG_DISP_SUB_USER, "没有 DMA、有 UMD 段 → 普通提交（照旧校验）");
  HtSubPacket(&P, 1u, 0u, 336u);
  Check(RkgDispCalcSubmitClass(&P, &Reason) == RKG_DISP_SUB_NULL, "Present 类、没有 DMA、有 UMD 段 → 空包（旧规则）");

  // 入参为空与原因码
  Reason = 0xFFFFFFFFu;
  Check(RkgDispCalcSubmitClass(NULL, &Reason) == RKG_DISP_SUB_REJECT && Reason == RKG_DISP_SUB_R_NULL,
        "输入为空 → 拒绝，原因 missing arguments");
  HtSubPacket(&P, 1u, 528u, 0u);
  P.PrivFlags = 0x0002u;
  Check(RkgDispCalcSubmitClass(&P, NULL) == RKG_DISP_SUB_PBLT, "原因码指针可以为空");

  Check(strcmp(RkgDispCalcSubmitClassName(RKG_DISP_SUB_NULL), "null package") == 0 &&
        strcmp(RkgDispCalcSubmitClassName(RKG_DISP_SUB_USER), "user submission") == 0 &&
        strcmp(RkgDispCalcSubmitClassName(RKG_DISP_SUB_PBLT), "present blt record") == 0 &&
        strcmp(RkgDispCalcSubmitClassName(RKG_DISP_SUB_REJECT), "refused present record") == 0,
        "分类名：null package / user submission / present blt record / refused present record");
  Check(strcmp(RkgDispCalcSubmitClassName(99u), "unknown") == 0, "未知分类 → unknown");
  Check(strcmp(RkgDispCalcSubmitReasonName(RKG_DISP_SUB_R_OK), "ok") == 0 &&
        strcmp(RkgDispCalcSubmitReasonName(RKG_DISP_SUB_R_EMPTY), "RKG_SUB_F_EMPTY_SYNC with RKG_SUB_F_PRESENT_BLT") == 0 &&
        strcmp(RkgDispCalcSubmitReasonName(RKG_DISP_SUB_R_FLAGS), "flags other than RKG_SUB_F_PRESENT_BLT") == 0 &&
        strcmp(RkgDispCalcSubmitReasonName(RKG_DISP_SUB_R_VERSION), "record version") == 0 &&
        strcmp(RkgDispCalcSubmitReasonName(99u), "unknown") == 0,
        "原因名：ok / empty sync / flags / record version / unknown");
}

// =====================================================================================================================
// KMD-MEM-ALLOC allocseg：CreateAllocation 的段选择与直接翻转的段门槛。
//   段选择：全部分配进光圈段（段号 1，集合位 0x1），段地址即光圈 IOVA；连续物理内存块这一段已退役。
//   可显示候选按共享表面的换算格式分档：能扫描的三种 32 位 RGB（A8R8G8B8、X8R8G8B8、A8B8G8R8，surfdesc.h 的
//   RKG_D3DFMT_*）与线性的 NV12、YUY2 保持在光圈段；其余（P010、AFBC 布局的 NV12 与 YUY2、没有描述的 0）降回
//   普通共享——光圈段、集合 0x1、CpuVisible 1、Demoted 1，内核写一行降回原因（只第一次）。主表面不看格式。
//   CpuVisible 恒 1：光圈段是系统内存后备，分配天然对 CPU 可见。
//   能力位：MiscCaps.DisplayableSupport 由 RkgDispCalcDisplayableCaps 按"显示开、vop_mmu 就绪、开关 Displayable
//   非 0"三个输入给，三个输入共 8 种组合。
//   门槛：系统的 DirectFlipMemoryRequirement 缺省 200 MB，带 DirectFlip 标志的段合计按报给系统的段长算，
//   硬件光标占尾部 64 KiB 之后的值才算（光圈段带这个标志）。
//   退役前板上旧读数：128 MiB 的预留块 0x8000000，
//   显式 256 MiB 的块 0x10000000，
//   普通分配 "seg 1 sets r/w 1 e 0"。
//   类型、段号、集合位常量与四个函数的原型都取 dispout_calc.h（dispout_calc.c 与 alloc.c 用同一份）。门槛 200 MB
//   是系统 DirectFlipMemoryRequirement 的缺省值；驱动侧常量 RKG_DISP_DFLIP_REQ_MB 在带内核头的 dispout_scan_k.h（只由 dispout.h 包含），本文件
//   包含不了，这里按数值写一份。
// =====================================================================================================================

#define HT_DFLIP_REQ_MB    200u
// DXGK_FLIPCAPS 的位 1（FlipOnVSyncMmIo）与位 4（FlipIndependent）[SDK: shared/d3dkmddi.h]。
// 显示开且 vop_mmu 就绪时报 0x00000012（位 1 的 0x2 加位 4 的 FlipIndependent 0x10）。
#define HT_FLIPCAPS_ONVSYNCMMIO   0x00000002u
#define HT_FLIPCAPS_INDEPENDENT   0x00000010u

// 段选择：回 1 且首选段、读/写集合与 CpuVisible 都对上才通过
static int
HtSegPlanIs (const RKG_DISP_SEG_IN *In, uint32_t Preferred, uint32_t Set, uint32_t CpuVisible)
{
  RKG_DISP_SEG_PLAN P;

  memset(&P, 0xA5, sizeof(P));
  return RkgDispCalcAllocSegPlan(In, &P) == 1 && P.PreferredSeg == Preferred && P.ReadSet == Set &&
         P.WriteSet == Set && P.CpuVisible == CpuVisible;
}

// 降回：结果为普通共享（段 1、集合 0x1、CpuVisible 1）且 Demoted = 1 才通过
static int
HtSegPlanDemotedIs (const RKG_DISP_SEG_IN *In)
{
  RKG_DISP_SEG_PLAN P;

  memset(&P, 0xA5, sizeof(P));
  return RkgDispCalcAllocSegPlan(In, &P) == 1 && P.PreferredSeg == RKG_DISP_SEG_APERTURE && P.ReadSet == RKG_DISP_SEG_APERTURE_SET &&
         P.WriteSet == RKG_DISP_SEG_APERTURE_SET && P.CpuVisible == 1u && P.Demoted == 1u;
}

// 能力位：两项都等于 Want 才通过。判据只看显示开关与 vop_mmu 就绪位：就绪时光圈段承载可上屏的分配。
static int
HtDflipCapsIs (uint32_t GpuDisplay, uint32_t Ready, uint32_t Want)
{
  RKG_DISP_DFLIP_CAPS C;

  memset(&C, 0xA5, sizeof(C));
  return RkgDispCalcDirectFlipCaps(GpuDisplay, Ready, &C) == 1 && C.SupportDirectFlip == Want &&
         C.FlipIndependent == Want;
}

// 就绪时的分配上报表一行：光圈段 1 / 0x1、CpuVisible 1；其余按入参比。显式驻留通知只有扫描测试分配报，
// 按物理地址访问则是入参（主表面、可扫描的可显示候选与测试分配报 1）。
static int
HtSegPlanReadyIs (const RKG_DISP_SEG_IN *In, uint32_t PermanentSysMem, uint32_t AccessedPhysically, uint32_t High,
                  uint32_t Demoted)
{
  RKG_DISP_SEG_PLAN P;

  memset(&P, 0xA5, sizeof(P));
  return RkgDispCalcAllocSegPlan(In, &P) == 1 && P.PreferredSeg == RKG_DISP_SEG_APERTURE &&
         P.ReadSet == RKG_DISP_SEG_APERTURE_SET && P.WriteSet == RKG_DISP_SEG_APERTURE_SET && P.CpuVisible == 1u &&
         P.OnlySeg2 == 0u && P.CpuVisDropped == 0u && P.PermanentSysMem == PermanentSysMem &&
         P.AccessedPhysically == AccessedPhysically && P.ExplicitResidency == In->Test &&
         P.Demoted == Demoted &&
         P.Priority == ((High != 0u) ? RKG_ALLOC_PRIORITY_HIGH : RKG_ALLOC_PRIORITY_NORMAL);
}

void
TestAllocSeg (void)
{
  RKG_DISP_SEG_IN  In;
  RKG_DISP_SEG_PLAN P;

  Section("KMD-MEM-ALLOC allocseg");

  Check(sizeof(RKG_DISP_SEG_IN) == 44u && sizeof(RKG_DISP_SEG_PLAN) == 44u, "dispout_calc.h 的输入 11 × 32 位、输出 11 × 32 位");
  Check(RKG_DISP_SEG_APERTURE == 1u && RKG_DISP_SEG_APERTURE_SET == 0x1u, "光圈段号 1，集合位 0x1（位号 = 段号 − 1）");
  Check(RKG_ALLOC_PRIV_F_DISPLAYABLE == 0x0020u &&
        (RKG_ALLOC_PRIV_F_DISPLAYABLE & (RKG_ALLOC_PRIV_F_NO_CPU_VISIBLE | RKG_ALLOC_PRIV_F_EXCLUSIVE |
                                         RKG_ALLOC_PRIV_F_UNCACHED | RKG_ALLOC_PRIV_F_SCANOUT |
                                         RKG_ALLOC_PRIV_F_SCANOUT_TEST)) == 0u,
        "契约头的可显示标志 0x0020，与 0x0001～0x0010 五位不重叠");
  Check((RKG_ALLOC_PRIV_F_DISPLAYABLE | RKG_ALLOC_PRIV_F_NO_CPU_VISIBLE) == 0x0021u,
        "修正档的私有标志组合 = F_DISPLAYABLE | F_NO_CPU_VISIBLE = 0x21");
  Check((HT_FLIPCAPS_ONVSYNCMMIO | HT_FLIPCAPS_INDEPENDENT) == 0x00000012u,
        "FlipCaps：板上 0x00000002 加上位 4 的 FlipIndependent 是 0x00000012");

  // 普通分配：全 0 输入 → 光圈段 1 / 0x1，CpuVisible 1，Demoted 0，按物理地址访问 0，PermanentSysMem 1，NORMAL
  memset(&In, 0, sizeof(In));
  memset(&P, 0xA5, sizeof(P));
  Check(RkgDispCalcAllocSegPlan(&In, &P) == 1 && P.PreferredSeg == RKG_DISP_SEG_APERTURE &&
        P.ReadSet == RKG_DISP_SEG_APERTURE_SET && P.WriteSet == RKG_DISP_SEG_APERTURE_SET && P.CpuVisible == 1u &&
        P.Demoted == 0u && P.AccessedPhysically == 0u && P.ExplicitResidency == 0u && P.PermanentSysMem == 1u &&
        P.Priority == RKG_ALLOC_PRIORITY_NORMAL,
        "普通分配 → 段 1 / 0x1，CpuVisible 1，PermanentSysMem 1，NORMAL");

  // 主表面：段 1 / 0x1，按物理地址访问 1，PermanentSysMem 0，HIGH
  memset(&In, 0, sizeof(In));
  In.Primary = 1u;
  memset(&P, 0xA5, sizeof(P));
  Check(RkgDispCalcAllocSegPlan(&In, &P) == 1 && P.AccessedPhysically == 1u && P.PermanentSysMem == 0u &&
        P.Priority == RKG_ALLOC_PRIORITY_HIGH, "主表面 → 按物理地址访问 1、PermanentSysMem 0、HIGH");

  // 可显示候选、格式可扫描：段 1 / 0x1，按物理地址访问 1，HIGH
  memset(&In, 0, sizeof(In));
  In.Displayable = 1u; In.Format = RKG_D3DFMT_A8R8G8B8;
  memset(&P, 0xA5, sizeof(P));
  Check(RkgDispCalcAllocSegPlan(&In, &P) == 1 && P.AccessedPhysically == 1u && P.Demoted == 0u &&
        P.Priority == RKG_ALLOC_PRIORITY_HIGH, "可显示候选（格式可扫描）→ 按物理地址访问 1、HIGH");

  // 可显示候选、格式不能扫描：段 1 / 0x1，记 Demoted 1，按物理地址访问 0，NORMAL，PermanentSysMem 1
  memset(&In, 0, sizeof(In));
  In.Displayable = 1u; In.Format = RKG_D3DFMT_A2B10G10R10;
  memset(&P, 0xA5, sizeof(P));
  Check(RkgDispCalcAllocSegPlan(&In, &P) == 1 && P.Demoted == 1u && P.AccessedPhysically == 0u &&
        P.Priority == RKG_ALLOC_PRIORITY_NORMAL && P.PermanentSysMem == 1u,
        "可显示候选（格式不能扫描）→ 段 1 / 0x1，Demoted 1，NORMAL，PermanentSysMem 1");

  // 扫描测试分配：段 1 / 0x1，按物理地址访问 1、显式驻留通知 1，PermanentSysMem 1，NORMAL，不看显示开关
  memset(&In, 0, sizeof(In));
  In.Test = 1u;
  memset(&P, 0xA5, sizeof(P));
  Check(RkgDispCalcAllocSegPlan(&In, &P) == 1 && P.AccessedPhysically == 1u && P.ExplicitResidency == 1u &&
        P.PermanentSysMem == 1u && P.Priority == RKG_ALLOC_PRIORITY_NORMAL,
        "扫描测试分配 → 段 1 / 0x1，按物理地址访问、显式驻留通知，PermanentSysMem 1，NORMAL");

  // 入参为空 → 回 0，输出不写
  P.PreferredSeg = 0xDEADBEEFu; P.ReadSet = 0xDEADBEEFu; P.WriteSet = 0xDEADBEEFu; P.CpuVisible = 0xDEADBEEFu;
  Check(RkgDispCalcAllocSegPlan(NULL, &P) == 0 && RkgDispCalcAllocSegPlan(&In, NULL) == 0 &&
        P.PreferredSeg == 0xDEADBEEFu, "入参为空 → 回 0，输出不写");

  // 能力位：只看显示开关与 vop_mmu 就绪位
  Check(sizeof(RKG_DISP_DFLIP_CAPS) == 8u, "dispout_calc.h 的能力位输出 2 × 32 位");
  Check(HtDflipCapsIs(1u, 1u, 1u), "显示开、就绪 → SupportDirectFlip 与 FlipIndependent 都是 1");
  Check(HtDflipCapsIs(0u, 1u, 0u), "GpuDisplay = 0 → 两项都是 0");
  Check(HtDflipCapsIs(1u, 0u, 0u), "未就绪 → 两项都是 0");
  {
    RKG_DISP_DFLIP_CAPS C;

    memset(&C, 0xA5, sizeof(C));
    Check(RkgDispCalcDirectFlipCaps(1u, 1u, NULL) == 0 && C.SupportDirectFlip == 0xA5A5A5A5u,
          "能力位输出为空 → 回 0，不写");
  }

  // 可显示分配的能力位：显示开、就绪、开关 Displayable 非 0 三者都成立回 1
  Check(RkgDispCalcDisplayableCaps(1u, 1u, 1u) == 1u, "显示开、就绪、Displayable 非 0 → 能力位 1");
  Check(RkgDispCalcDisplayableCaps(0u, 1u, 1u) == 0u, "GpuDisplay = 0 → 能力位 0");
  Check(RkgDispCalcDisplayableCaps(1u, 0u, 1u) == 0u, "未就绪 → 能力位 0");
  Check(RkgDispCalcDisplayableCaps(1u, 1u, 0u) == 0u, "开关 Displayable = 0 → 能力位 0");

  // 门槛：缺省 200 MB，按报给系统的段长算（纯边界函数）
  Check(HT_DFLIP_REQ_MB == 200u, "系统缺省 DirectFlipMemoryRequirement = 200 MB");
  Check(RkgDispCalcDirectFlipSegOk(0x08000000ull, HT_DFLIP_REQ_MB) == 0, "128 MB → 低于门槛");
  Check(RkgDispCalcDirectFlipSegOk(0x10000000ull, HT_DFLIP_REQ_MB) == 1, "256 MB → 达到门槛");
  Check(RkgDispCalcDirectFlipSegOk(0x10000000ull - 0x10000ull, HT_DFLIP_REQ_MB) == 1, "256 MB 减光标 64 KiB → 仍达到门槛");
  Check(RkgDispCalcDirectFlipSegOk(0x0C800000ull - 0x10000ull, HT_DFLIP_REQ_MB) == 0, "200 MB 减光标 64 KiB → 低于门槛");
  Check(RkgDispCalcDirectFlipSegOk(0x0C800000ull - 0x1000ull, HT_DFLIP_REQ_MB) == 0, "200 MB 减一页 → 低于门槛");
  Check(RkgDispCalcDirectFlipSegOk(0x0C800000ull, HT_DFLIP_REQ_MB) == 1, "恰好 200 MB → 达到门槛（边界算达到）");
  Check(RkgDispCalcDirectFlipSegOk(0x0C7FFFFFull, HT_DFLIP_REQ_MB) == 0, "200 MB 减 1 字节 → 低于门槛");
  Check(RkgDispCalcDirectFlipSegOk(0ull, HT_DFLIP_REQ_MB) == 0, "0 字节 → 低于门槛");
  Check(RkgDispCalcDirectFlipSegOk(0x10000000ull, 256u) == 1 && RkgDispCalcDirectFlipSegOk(0x10000000ull, 512u) == 0,
        "门槛换成 256 / 512 MB：256 MB 达到 256、低于 512");
}

// =====================================================================================================================
// KMD-MEM-SCAN apertureseg（vop_mmu 就绪后的光圈段）：段描述、分配上报表的第二张表、能力位。
//   就绪时（RkgVopMmuReady 非 0、接管时打开了分页）光圈段（段号 1）承载全部可上屏的分配：只报这一个段，段基址是
//   页表规划里的光圈 IOVA 基址 B，长度 1 GiB，标志带 DirectFlip（0x400）。系统给的段内地址直接就是 VOP2 的地址。
//   未就绪时：基址 0、256 MiB、不带 DirectFlip，只报光圈段一个。
//   分配上报表就绪时：全部放段 1 / 0x1、CpuVisible 恒 1；主表面与能扫描的可显示候选报 HIGH 且 PermanentSysMem 0；
//   不能扫描的可显示候选仍放段 1、记 Demoted、优先级 NORMAL、PermanentSysMem 按资源分配为 0 其余 1；测试分配也放
//   段 1（驻留即映射）。能力位判据：显示开且 vop_mmu 就绪。
//   真实输入：开发板原文的 4K 固件交接几何 FwScanPa 0xE5D10000、一帧 15360 × 2160 = 0x1FA4000 字节，
//   开发板原文的 1080p 读数 0xE76E0000 + 0x7E9000；两者都在 0xD0000000 以上、4 GiB 以下，
//   第一个候选 0x40000000 与固件窗口（按 4 MiB 取整）不相交，光圈基址取它。
// =====================================================================================================================

#define HT_APERTURE_SEG_SIZE       0x10000000ull   // 未就绪的光圈段长 256 MiB
#define HT_APERTURE_SEG_SIZE_READY 0x40000000ull   // 就绪后的光圈段长 1 GiB
#define HT_SEG_F_APERTURE          0x00000001u     // DXGK_SEGMENTFLAGS 的位 0、2、6、10
#define HT_SEG_F_CPUVISIBLE        0x00000004u
#define HT_SEG_F_POPULATED         0x00000040u
#define HT_SEG_F_DIRECTFLIP        0x00000400u
#define HT_SEG_KEEP                0x00000180u     // 待机与休眠保留位（0x80 | 0x100）
// 光圈段的基础标志不含 PopulatedFromSystemMemory（0x40）：该位在光圈段上无效且被忽略（DXGK_SEGMENTFLAGS 文档原文）
#define HT_SEG_F_BASE              (HT_SEG_F_APERTURE | HT_SEG_F_CPUVISIBLE)   // 0x5

void
TestApertureSeg (void)
{
  RKG_DISP_SEGDESC_PLAN  S;
  RKG_DISP_SEG_IN        In;
  RKG_VOPMMU_PLAN        V;
  uint32_t               Iface = 0x00010000u;   // 高于 WDDM 2.0 的接口版本（0x5023），LocalBudgetGroup 应当置位

  Section("KMD-MEM-SCAN apertureseg");

  // 常量：两个段长与段标志位
  Check(sizeof(RKG_DISP_SEGDESC_PLAN) == 32u && HT_APERTURE_SEG_SIZE == 0x10000000ull &&
        HT_APERTURE_SEG_SIZE_READY == 0x40000000ull,
        "光圈段描述 32 字节（三个 64 位加两个 32 位）；未就绪 256 MiB、就绪 1 GiB");
  Check(RKG_DISP_APERTURE_SEG_SIZE == HT_APERTURE_SEG_SIZE &&
        RKG_DISP_APERTURE_SEG_SIZE_READY == RKG_VOPMMU_APERTURE_SIZE &&
        RKG_DISP_APERTURE_SEG_SIZE_READY == HT_APERTURE_SEG_SIZE_READY,
        "就绪的光圈段长与 vopmmu.h 的 RKG_VOPMMU_APERTURE_SIZE 同值（段描述与页表规划对得上）");
  Check(RKG_DISP_SEGDESC_F_APERTURE == HT_SEG_F_APERTURE && RKG_DISP_SEGDESC_F_CPUVISIBLE == HT_SEG_F_CPUVISIBLE &&
        RKG_DISP_SEGDESC_F_POPULATED == HT_SEG_F_POPULATED && RKG_DISP_SEGDESC_F_DIRECTFLIP == HT_SEG_F_DIRECTFLIP,
        "段标志位照 DXGK_SEGMENTFLAGS 的次序：Aperture 0x1、CpuVisible 0x4、Populated 0x40、DirectFlip 0x400");

  // 未就绪：光圈段基址 0、256 MiB、0x185，只报 1 个段
  memset(&S, 0xA5, sizeof(S));
  Check(RkgDispCalcApertureSeg(0u, 0ull, HT_SEG_KEEP, &S) == 1u && S.BaseAddress == 0ull &&
        S.Size == HT_APERTURE_SEG_SIZE && S.CommitLimit == HT_APERTURE_SEG_SIZE &&
        S.Flags == (HT_SEG_F_BASE | HT_SEG_KEEP) && S.Segments == 1u,
        "未就绪：基址 0、256 MiB、标志 0x185、段数 1");
  Check((S.Flags & HT_SEG_F_POPULATED) == 0u,
        "未就绪：光圈段标志不含 PopulatedFromSystemMemory 0x40（该位在光圈段上无效且被忽略）");
  Check(RkgQaiApertureSegFlags(S.Flags, 0u, Iface) == 0x00080185u,
        "未就绪、基础标志 0x185 加 LocalBudgetGroup → 0x00080185");
  Check(RkgQaiApertureSegFlags(S.Flags, 0u, Iface) == (0x000801C5u & ~HT_SEG_F_POPULATED),
        "[board] 改前开发板实测的光圈段标志字 0x000801C5 去掉 0x40 即为 0x00080185，其余位不变");
  memset(&S, 0xA5, sizeof(S));
  Check(RkgDispCalcApertureSeg(0u, 0x40000000ull, HT_SEG_KEEP, &S) == 1u && S.BaseAddress == 0ull &&
        S.Flags == (HT_SEG_F_BASE | HT_SEG_KEEP),
        "未就绪时即使给了光圈基址也不用：仍报基址 0、不带 DirectFlip");

  // 就绪：基址 = 光圈 IOVA 基址 B、1 GiB、带 DirectFlip、只报一个段
  memset(&S, 0xA5, sizeof(S));
  Check(RkgDispCalcApertureSeg(1u, 0x40000000ull, HT_SEG_KEEP, &S) == 1u && S.BaseAddress == 0x40000000ull &&
        S.Size == HT_APERTURE_SEG_SIZE_READY && S.CommitLimit == HT_APERTURE_SEG_SIZE_READY &&
        S.Flags == (HT_SEG_F_BASE | HT_SEG_KEEP | HT_SEG_F_DIRECTFLIP) && S.Segments == 1u,
        "就绪：基址 0x40000000、1 GiB、标志 0x585（0x1 | 0x4 | 0x400 | 保留位）、只报 1 个段");
  Check(RkgQaiApertureSegFlags(S.Flags, 0u, Iface) == 0x00080585u && (S.Flags & HT_SEG_F_POPULATED) == 0u,
        "就绪、基础标志 0x585 加 LocalBudgetGroup → 0x00080585，不含 0x40");
  Check(RkgDispCalcApertureSeg(1u, 0x80000000ull, HT_SEG_KEEP, &S) == 1u && S.BaseAddress == 0x80000000ull &&
        S.Size == HT_APERTURE_SEG_SIZE_READY && S.Segments == 1u,
        "就绪、第二个候选 0x80000000：照用，段数仍 1");
  Check(RkgDispCalcApertureSeg(1u, 0xC0000000ull, HT_SEG_KEEP, &S) == 1u && S.BaseAddress == 0xC0000000ull &&
        S.Size == HT_APERTURE_SEG_SIZE_READY,
        "就绪、第三个候选 0xC0000000：照用");
  Check(RkgDispCalcApertureSeg(1u, 0xC0000000ull, 0u, &S) == 1u &&
        S.Flags == (HT_SEG_F_BASE | HT_SEG_F_DIRECTFLIP) && S.Segments == 1u,
        "保留位的组合被拒（0）时标志里没有保留位，其余取值不变");
  // 基址装不下 1 GiB：回 0，按未就绪的值填好（调用点写原因）。
  memset(&S, 0xA5, sizeof(S));
  Check(RkgDispCalcApertureSeg(1u, 0ull, HT_SEG_KEEP, &S) == 0u && S.BaseAddress == 0ull &&
        S.Size == HT_APERTURE_SEG_SIZE && S.Flags == (HT_SEG_F_BASE | HT_SEG_KEEP) && S.Segments == 1u,
        "就绪而基址为 0 → 回 0，按未就绪的值填好（基址 0、256 MiB、段数 1，与能力位的 256 MiB 上限一致）");
  Check(RkgDispCalcApertureSeg(1u, 0x3FFFFFFFull, HT_SEG_KEEP, &S) == 0u && S.BaseAddress == 0ull,
        "就绪而基址 0x3FFFFFFF 小于 1 GiB → 回 0，不用这个基址（段尾看不到）");
  memset(&S, 0xA5, sizeof(S));
  Check(RkgDispCalcApertureSeg(1u, 0x40000000ull, HT_SEG_KEEP, NULL) == 0u,
        "输出为空 → 回 0");

  // 真实输入：开发板原文的固件交接几何。4K 一帧 15360 × 2160 = 0x1FA4000（开发板实测 FwScanPa 0xE5D10000），
  // 1080p 读数 0xE76E0000 + 0x7E9000。两个窗口都在 4 GiB 以下的高地址段；第一个候选 0x40000000 与它们不相交。
  Check(RkgVopMmuCalcPlan(0xE5D10000ull, 0x1FA4000ull, &V) == 1u && V.ApertureBase == 0x40000000ull &&
        RkgDispCalcApertureSeg(1u, V.ApertureBase, HT_SEG_KEEP, &S) == 1u && S.BaseAddress == 0x40000000ull &&
        S.Size == HT_APERTURE_SEG_SIZE_READY && S.Segments == 1u,
        "开发板 4K 交接几何（FwScanPa 0xE5D10000、0x1FA4000）→ 光圈基址 0x40000000，段描述基址相同、1 GiB");
  Check(RkgVopMmuCalcPlan(0xE76E0000ull, 0x7E9000ull, &V) == 1u && V.ApertureBase == 0x40000000ull &&
        HT_APERTURE_SEG_SIZE_READY >= (200ull << 20),
        "开发板 1080p 读数（0xE76E0000 + 0x7E9000）→ 光圈基址 0x40000000；1 GiB 高于系统缺省的直接翻转门槛 200 MB");
  Check(RkgDispCalcDirectFlipSegOk(HT_APERTURE_SEG_SIZE_READY - 0x10000ull, HT_DFLIP_REQ_MB) == 1,
        "就绪时光圈段 1 GiB 减光标 64 KiB 仍达到直接翻转门槛");

  // 分配上报表第二张表：就绪时全部放段 1 / 0x1、CpuVisible 恒 1
  memset(&In, 0, sizeof(In));
  In.VopMmuReady = 1u; In.GpuDisplay = 1u;
  Check(HtSegPlanReadyIs(&In, 1u, 0u, 0u, 0u),
        "就绪、普通分配：段 1 / 0x1，CpuVisible 1，PermanentSysMem 1，NORMAL");
  In.Resource = 1u;
  Check(HtSegPlanReadyIs(&In, 0u, 0u, 0u, 0u), "就绪、普通资源分配：PermanentSysMem 0，其余同普通分配");
  memset(&In, 0, sizeof(In));
  In.VopMmuReady = 1u; In.GpuDisplay = 1u;In.Primary = 1u;
  Check(HtSegPlanReadyIs(&In, 0u, 1u, 1u, 0u),
         "就绪、主表面：段 1 / 0x1，PermanentSysMem 0，按物理地址访问（驻留即映射进光圈），HIGH（换出时画面要等它换回）");
  In.Resource = 1u;
  Check(HtSegPlanReadyIs(&In, 0u, 1u, 1u, 0u), "就绪、主表面带资源标志：取值不变（主表面本就报 0）");
  In.Resource = 0u; In.Format = RKG_D3DFMT_A2B10G10R10; In.Layout = 0u;
  Check(HtSegPlanReadyIs(&In, 0u, 1u, 1u, 0u), "就绪、主表面、格式不能扫描：仍 HIGH、按物理地址访问、Demoted 0（主表面不看格式）");
  memset(&In, 0, sizeof(In));
  In.VopMmuReady = 1u; In.GpuDisplay = 1u;In.Displayable = 1u; In.Format = RKG_D3DFMT_A8R8G8B8;
  Check(HtSegPlanReadyIs(&In, 0u, 1u, 1u, 0u),
         "就绪、可显示候选（格式可扫描）：段 1 / 0x1，PermanentSysMem 0，按物理地址访问，HIGH，Demoted 0");
  In.Resource = 1u;
  Check(HtSegPlanReadyIs(&In, 0u, 1u, 1u, 0u), "就绪、可显示候选带资源标志：取值不变");
  In.Resource = 0u; In.Format = RKG_D3DFMT_A2B10G10R10;   // 10 位线性不能扫描
  Check(HtSegPlanReadyIs(&In, 1u, 0u, 0u, 1u),
        "就绪、可显示候选（格式不能扫描）：仍放段 1 / 0x1，PermanentSysMem 1，NORMAL，记 Demoted");
  In.Resource = 1u;
  Check(HtSegPlanReadyIs(&In, 0u, 0u, 0u, 1u), "就绪、不能扫描的可显示候选带资源标志：PermanentSysMem 0，其余不变");
  memset(&In, 0, sizeof(In));
  In.VopMmuReady = 1u; In.GpuDisplay = 1u;
  In.Displayable = 1u; In.DisplayableNoCpu = 1u; In.Format = RKG_D3DFMT_A8R8G8B8;
  Check(HtSegPlanReadyIs(&In, 0u, 1u, 1u, 0u),
         "就绪、可显示候选带 F_NO_CPU_VISIBLE（0x21）：CpuVisible 仍报 1（光圈段是系统内存，天然 CPU 可见），按物理地址访问");
  memset(&In, 0, sizeof(In));
  In.VopMmuReady = 1u; In.Test = 1u;
  Check(HtSegPlanReadyIs(&In, 1u, 1u, 0u, 0u),
         "就绪、扫描测试分配：段 1 / 0x1，PermanentSysMem 1，按物理地址访问、显式驻留通知，NORMAL，不看显示开关");
  // 就绪时全部放光圈段 1，能力位只看就绪
  memset(&In, 0, sizeof(In));
  In.VopMmuReady = 1u; In.GpuDisplay = 1u;In.Primary = 1u; In.DdiLevel = 30u;
  Check(HtSegPlanReadyIs(&In, 0u, 1u, 1u, 0u),
         "就绪、主表面 3.0 档：段 1 / 0x1，CpuVisible 1（光圈段在集合里，3.0 的规则不改它），HIGH");
  In.Primary = 0u;
  Check(HtSegPlanReadyIs(&In, 1u, 0u, 0u, 0u), "就绪、普通分配：取值与就绪口径相同");
  // 未就绪时这些输入同样放光圈段 1 / 0x1
  memset(&In, 0, sizeof(In));
  In.GpuDisplay = 1u; In.Primary = 1u;
  Check(HtSegPlanReadyIs(&In, 0u, 1u, 1u, 0u), "未就绪、主表面：段 1 / 0x1，按物理地址访问 1，HIGH");
  memset(&In, 0, sizeof(In));
  In.GpuDisplay = 1u; In.Test = 1u;
  Check(HtSegPlanReadyIs(&In, 1u, 1u, 0u, 0u), "未就绪、测试分配：段 1 / 0x1，按物理地址访问、显式驻留通知");
  memset(&In, 0, sizeof(In));
  In.GpuDisplay = 1u;
  Check(HtSegPlanIs(&In, RKG_DISP_SEG_APERTURE, RKG_DISP_SEG_APERTURE_SET, 1u), "未就绪、普通分配：段 1 / 0x1");

  // 按物理地址访问一列（就绪时的六类分配逐项比八个字段）。真实输入：开发板上 dwm 的主表面是标准分配类型 1、私有标志 0、
  // Flags.Resource = 1，换算格式 21、1920x1080，开发板实测 Flags = CpuVisible | ManagedPrimary、PreferredSegment = 1；
  // 扫描测试分配是 F_SCANOUT_TEST、8 MiB、设备分配。
  {
    RKG_DISP_SEG_PLAN T;
    uint32_t           Bad = 0u;
    uint32_t           i;
    struct { const char *Name; uint32_t Primary, Displayable, NoCpu, Format, Layout, Test, ScanoutFlag, Resource;
             uint32_t Psm, Ap, Er, Pri, Dem; } R[] = {
      { "main surface with F_SCANOUT",            1u, 0u, 0u,  0u, 0u, 0u, 1u, 0u, 0u, 1u, 0u, RKG_ALLOC_PRIORITY_HIGH,   0u },
      { "standard allocation type 1 (dwm)",       1u, 0u, 0u, 21u, 0u, 0u, 0u, 1u, 0u, 1u, 0u, RKG_ALLOC_PRIORITY_HIGH,   0u },
      { "displayable, format 21 linear",          0u, 1u, 0u, 21u, 0u, 0u, 0u, 1u, 0u, 1u, 0u, RKG_ALLOC_PRIORITY_HIGH,   0u },
      { "displayable, format 31 linear",          0u, 1u, 0u, 31u, 0u, 0u, 0u, 0u, 1u, 0u, 0u, RKG_ALLOC_PRIORITY_NORMAL, 1u },
      { "ordinary allocation",                    0u, 0u, 0u,  0u, 0u, 0u, 0u, 0u, 1u, 0u, 0u, RKG_ALLOC_PRIORITY_NORMAL, 0u },
      { "F_SCANOUT_TEST",                         0u, 0u, 0u,  0u, 0u, 1u, 0u, 0u, 1u, 1u, 1u, RKG_ALLOC_PRIORITY_NORMAL, 0u },
    };
    for (i = 0; i < (uint32_t)(sizeof(R) / sizeof(R[0])); i++) {
      memset(&In, 0, sizeof(In));
      In.VopMmuReady = 1u; In.GpuDisplay = 1u;In.DdiLevel = 30u;
      In.Primary = R[i].Primary; In.Displayable = R[i].Displayable; In.DisplayableNoCpu = R[i].NoCpu;
      In.Format = R[i].Format; In.Layout = R[i].Layout; In.Test = R[i].Test; In.ScanoutFlag = R[i].ScanoutFlag;
      In.Resource = R[i].Resource;
      (void)RkgDispCalcAllocSegPlan(&In, &T);
      if (!(T.PreferredSeg == RKG_DISP_SEG_APERTURE && T.ReadSet == RKG_DISP_SEG_APERTURE_SET &&
            T.WriteSet == RKG_DISP_SEG_APERTURE_SET && T.CpuVisible == 1u && T.PermanentSysMem == R[i].Psm &&
            T.AccessedPhysically == R[i].Ap && T.ExplicitResidency == R[i].Er && T.Priority == R[i].Pri &&
            T.Demoted == R[i].Dem && T.OnlySeg2 == 0u && T.CpuVisDropped == 0u)) {
        Bad++;
        printf("  aperture table row %u (%s) mismatch\n", i, R[i].Name);
      }
    }
    Check(Bad == 0u,
          "就绪时的上报表六行：主表面（F_SCANOUT 与标准类型 1）与可扫描的可显示候选报 AccessedPhysically 1、显式驻留通知 0；不可扫描的候选与普通分配报 0；测试分配两位都 1（不一致 %u）", Bad);
    memset(&In, 0, sizeof(In));
    In.VopMmuReady = 1u; In.Displayable = 1u; In.Format = RKG_D3DFMT_A2B10G10R10; In.Layout = 1u;   // AFBC
    Check(HtSegPlanReadyIs(&In, 0u, 1u, 1u, 0u), "就绪、可显示候选格式 31 AFBC（可扫描）：按物理地址访问 1、HIGH");
    memset(&In, 0, sizeof(In));
    In.VopMmuReady = 1u; In.Displayable = 1u; In.DisplayableNoCpu = 1u; In.Format = RKG_D3DFMT_A2B10G10R10; In.Layout = 0u;
    Check(HtSegPlanReadyIs(&In, 1u, 0u, 0u, 1u), "就绪、可显示候选格式 31 线性带 F_NO_CPU_VISIBLE：按物理地址访问 0、Demoted");
  }
}

// =====================================================================================================================
// KMD-MEM-SCAN aperturepte（渲染页表对光圈段分配的换算，vopmmu.h 的 RkgVopMmuCalcApPteIova / RkgVopMmuCalcApPteEnt）：
//   就绪后带 AccessedPhysically 的分配驻留在光圈段（段号 1），VidMm 写的 GPU 页表项 PageAddress 是光圈里的页地址；
//   渲染引擎要的是这一页的物理地址，经光圈页表换算。两种口径都收：段内页号加基址，或值本身落在光圈 [B, B + Size) 内。
//   表项有效且不是哑页 → 物理页等于该项解出的地址；表项无效、指向驱动哑页或 VidMm 的哑页 → 拒绝。
//   真实输入：开发板实测光圈基址 0x40000000、长 1 GiB；MAP 的 off 0x0 pages 2048 → iova 0x40000000；UNMAP 的哑页
//   0x11a8ae000。
// =====================================================================================================================

#define HT_AP_IOVA_BASE   0x40000000ull   // 开发板实测：光圈 IOVA 基址
#define HT_AP_VID_DUMMY   0x11a8ae000ull  // 开发板实测：VidMm 撤下时给的哑页

void
TestAperturePte (void)
{
  RKG_VOPMMU_PLAN P;
  uint64_t         Iova;
  uint64_t         Pa;
  uint32_t         Ent;

  Section("KMD-MEM-SCAN aperturepte");
  memset(&P, 0, sizeof(P));
  P.ApertureBase = HT_AP_IOVA_BASE;
  P.ApertureSize = RKG_VOPMMU_APERTURE_SIZE;
  P.AperturePages = RKG_VOPMMU_APERTURE_PAGES;

  // 页地址 → 光圈 IOVA：段内页号口径（开发板实测 MAP 的 off 0 → iova 0x40000000）
  Check(RkgVopMmuCalcApPteIova(&P, 0x0ull, &Iova) == 1u && Iova == 0x40000000ull,
        "segment page 0 (board: MAP off 0x0 -> iova 0x40000000) -> aperture iova 0x40000000");
  Check(RkgVopMmuCalcApPteIova(&P, 0x7FFull, &Iova) == 1u && Iova == 0x407FF000ull,
        "segment page 0x7FF (last page of the 8 MiB test allocation) -> 0x407FF000");
  Check(RkgVopMmuCalcApPteIova(&P, 0x3FFFFull, &Iova) == 1u && Iova == 0x7FFFF000ull,
        "segment page 0x3FFFF (last page of the 1 GiB aperture) -> 0x7FFFF000");
  // 光圈地址口径（翻页的物理地址 = 段基址 + 段内偏移）
  Check(RkgVopMmuCalcApPteIova(&P, 0x40000ull, &Iova) == 1u && Iova == 0x40000000ull,
        "page address already in the aperture 0x40000 -> kept as 0x40000000");
  Check(RkgVopMmuCalcApPteIova(&P, 0x7FFFFull, &Iova) == 1u && Iova == 0x7FFFF000ull,
        "page address already in the aperture 0x7FFFF (last page) -> kept");
  // 不在光圈里。段内页号 0x40000 起越出光圈，这个数值只可能按光圈地址读（光圈首页）：两种口径在各自合法的范围内不重叠。
  Check(RkgVopMmuCalcApPteIova(&P, 0x40000ull, &Iova) == 1u && Iova == 0x40000000ull,
        "value 0x40000: not a valid segment page (past the end), read as aperture address -> 0x40000000");
  Check(RkgVopMmuCalcApPteIova(&P, 0x80000000ull >> 12, &Iova) == 0u && Iova == 0ull,
        "page address 0x80000000 (aperture end) -> refused");
  Check(RkgVopMmuCalcApPteIova(&P, 0xFFFFFFFFFFFFull, &Iova) == 0u && Iova == 0ull, "all 52 bits set -> refused");
  Check(RkgVopMmuCalcApPteIova(NULL, 0x0ull, &Iova) == 0u && Iova == 0ull, "no plan -> refused");
  P.ApertureSize = 0u;
  Check(RkgVopMmuCalcApPteIova(&P, 0x0ull, &Iova) == 0u, "aperture size 0 -> refused");
  P.ApertureSize = RKG_VOPMMU_APERTURE_SIZE;
  // 第二个候选基址 0x80000000 时段内页号与光圈地址两种口径也不重叠
  P.ApertureBase = 0x80000000ull;
  Check(RkgVopMmuCalcApPteIova(&P, 0x1ull, &Iova) == 1u && Iova == 0x80001000ull &&
        RkgVopMmuCalcApPteIova(&P, 0x80001ull, &Iova) == 1u && Iova == 0x80001000ull,
        "base 0x80000000: segment page 1 and aperture address 0x80001000 both give iova 0x80001000");
  P.ApertureBase = HT_AP_IOVA_BASE;

  // 表项 → 物理页（表项按 rk_iommu_v2.h 的 RkgVidMmuEnt 编码，与驱动写表同一份）
  Ent = RkgVidMmuEnt(0x123456000ull, RKG_VID_MMU_ENT_VALID | RKG_VID_MMU_ENT_READ | RKG_VID_MMU_ENT_WRITE);
  Check(RkgVopMmuCalcApPteEnt(Ent, RkgVidMmuEntPa(Ent), 0xDead000ull, HT_AP_VID_DUMMY, 0ull, &Pa) == RKG_VOPMMU_APTE_OK &&
        Pa == 0x123456000ull, "mapped entry -> physical page equals the address decoded from the entry");
  Ent = RkgVidMmuEnt(0xE76E0000ull, RKG_VID_MMU_ENT_VALID | RKG_VID_MMU_ENT_READ | RKG_VID_MMU_ENT_WRITE);
  Check(RkgVopMmuCalcApPteEnt(Ent, RkgVidMmuEntPa(Ent), 0xDead000ull, HT_AP_VID_DUMMY, 0ull, &Pa) == RKG_VOPMMU_APTE_OK &&
        Pa == 0xE76E0000ull, "high page (board frame buffer pa 0xE76E0000) -> decodes back to the same address");
  Ent = RkgVidMmuEnt(HT_AP_VID_DUMMY, RKG_VID_MMU_ENT_VALID | RKG_VID_MMU_ENT_READ | RKG_VID_MMU_ENT_WRITE);
  Check(RkgVopMmuCalcApPteEnt(Ent, RkgVidMmuEntPa(Ent), 0xDead000ull, HT_AP_VID_DUMMY, 0ull, &Pa) == RKG_VOPMMU_APTE_DUMMY &&
        Pa == 0ull, "entry points to VidMm's dummy page (board 0x11a8ae000) -> refused");
  Check(RkgVopMmuCalcApPteEnt(Ent, RkgVidMmuEntPa(Ent), 0xDead000ull, 0ull, HT_AP_VID_DUMMY, &Pa) == RKG_VOPMMU_APTE_DUMMY,
        "dummy page recorded in the second slot (VidMm changed its dummy page) -> refused too");
  Ent = RkgVidMmuEnt(0xDead000ull, RKG_VID_MMU_ENT_VALID | RKG_VID_MMU_ENT_READ | RKG_VID_MMU_ENT_WRITE);
  Check(RkgVopMmuCalcApPteEnt(Ent, RkgVidMmuEntPa(Ent), 0xDead000ull, HT_AP_VID_DUMMY, 0ull, &Pa) == RKG_VOPMMU_APTE_DUMMY &&
        Pa == 0ull, "entry points to the driver's dummy page -> refused");
  Ent = RkgVidMmuEnt(0x123456000ull, RKG_VID_MMU_ENT_READ | RKG_VID_MMU_ENT_WRITE);
  Check(RkgVopMmuCalcApPteEnt(Ent, RkgVidMmuEntPa(Ent), 0xDead000ull, HT_AP_VID_DUMMY, 0ull, &Pa) == RKG_VOPMMU_APTE_DUMMY,
        "entry without the valid bit -> refused");
  Check(RkgVopMmuCalcApPteEnt(0u, 0ull, 0xDead000ull, HT_AP_VID_DUMMY, 0ull, &Pa) == RKG_VOPMMU_APTE_DUMMY && Pa == 0ull,
        "entry 0 (no page table under the directory entry) -> refused");
  Check(RKG_VOPMMU_ENT_VALID == RKG_VID_MMU_ENT_VALID, "vopmmu.h entry valid bit equals rk_iommu_v2.h");
}

// =====================================================================================================================
// DSP-PRES-IFLIP flipalloc：翻页按 hAllocation 的分配记录核对。
//   分类：标准分配 SHAREDPRIMARYSURFACE（= 1）或 F_SCANOUT → dwm 主表面；F_DISPLAYABLE（0x0020）→ 可显示分配；
//   其余 → 其它。主表面的优先级高于可显示标志。
//   核对：分配与提交模式的宽、高、行距、格式都要相同；路径旋转不是 IDENTITY（1）时可显示分配判不兼容，
//   主表面与其它分配不受旋转影响。记录没填（宽高行距格式任一为 0）或入参为空时回"记录不可用"。
//   快照另带色度起点（NV12、P010 两平面格式的色度平面在分配内的偏移）；叠加窗口的色度地址与整块长度按它算。
//   RkgDispCalcMpoAllocScannable 按快照的段集合判这份分配能不能按物理地址上屏，核对与翻页共用。
//   板上原值：
//     * 提交模式 1920x1080 stride 7680 fmt 21 rot 1；
//     * 主表面分配记录本身：type 1、1920x1080、fmt 21、pitch 7680、段 2；
//     * dwm 的交换链缓冲 1920x1080 B8G8R8A8 行距 7680，
//       B8G8R8A8 在 RkgSurfValidate 里转成 D3DDDIFMT_A8R8G8B8 = 21（surfdesc.h:63-64）；
//     * 可显示的翻页模型缓冲 1920x1080 B8G8R8A8 MiscFlags 0x20002（含 DISPLAYABLE 0x2）BindFlags 0xa8
//       分配记录侧为 1920x1080 / pitch 7680 / fmt 21。
//   分配快照、提交模式两个类型、函数原型与窗口号、布局常量取 dispout_calc.h 与 dispout_regs.h；分类号、原因码与
//   标准分配类型定义在带内核头的 dispout_state.h（只由 dispout.h 包含），本文件包含不了，下面按数值写一份。
// =====================================================================================================================

#define HT_FLIP_CLASS_MAIN         0u
#define HT_FLIP_CLASS_DISPLAYABLE  1u
#define HT_FLIP_CLASS_OTHER        2u
#define HT_FLIP_STD_PRIMARY        1u
#define HT_DFLIP_R_OK              0u
#define HT_DFLIP_R_RECORD          1u
#define HT_DFLIP_R_WIDTH           2u
#define HT_DFLIP_R_HEIGHT          3u
#define HT_DFLIP_R_PITCH           4u
#define HT_DFLIP_R_FORMAT          5u
#define HT_DFLIP_R_ROTATION        6u
#define HT_DFLIP_R_10BIT_LINEAR    7u
#define HT_DFLIP_R_10BIT_WINDOW    8u
#define HT_DFLIP_R_COUNT           9u
#define HT_ROT_IDENTITY            1u
#define HT_ROT_90                  2u
// 10 位格式：D3DDDIFMT_A2B10G10R10 = 31、A2R10G10B10 = 35。
#define HT_FMT_10BIT               31u
#define HT_FMT_10BIT_RB            35u

// 板上提交模式：1920x1080、行距 7680、fmt 21、rot 1。
static const RKG_DISP_DFLIP_MODE HtDfBoardMode = { 1920u, 1080u, 7680u, 21u, HT_ROT_IDENTITY };

// 按板上原值造一份分配记录：1920x1080、行距 7680、格式 21。
static RKG_DISP_FLIP_ALLOC
HtDfAlloc (uint32_t Width, uint32_t Height, uint32_t Pitch, uint32_t Format)
{
  RKG_DISP_FLIP_ALLOC A;

  memset(&A, 0, sizeof(A));
  A.Width = Width;
  A.Height = Height;
  A.Pitch = Pitch;
  A.Format = Format;
  A.Magic = 0x41474B52u;      // RKG_ALLOC_MAGIC
  A.PreferredSeg = 1u;
  A.SegSet = 0x1u;
  return A;
}

static int
HtDfAllocIs (const RKG_DISP_DFLIP_MODE *Mode, const RKG_DISP_FLIP_ALLOC *Alloc, uint32_t Class, uint32_t Want)
{
  // 8 位格式与窗口类别无关：用 Esmart 桌面窗口运行用例。
  return RkgDispCalcDirectFlipAlloc(Mode, Alloc, Class, RKG_DISP_WIN_ESMART2) == Want;
}

static int
HtDfAllocWinIs (const RKG_DISP_DFLIP_MODE *Mode, const RKG_DISP_FLIP_ALLOC *Alloc, uint32_t Class, uint32_t Window,
                uint32_t Want)
{
  return RkgDispCalcDirectFlipAlloc(Mode, Alloc, Class, Window) == Want;
}

void
TestFlipAlloc (void)
{
  RKG_DISP_FLIP_ALLOC A;
  RKG_DISP_DFLIP_MODE  M;
  uint32_t        Rot;

  Section("DSP-PRES-IFLIP flipalloc");

  // 类型、常量与契约头一致
  Check(sizeof(RKG_DISP_FLIP_ALLOC) == 88u && offsetof(RKG_DISP_FLIP_ALLOC, OwnerPid) == 8u &&
        offsetof(RKG_DISP_FLIP_ALLOC, Magic) == 16u && offsetof(RKG_DISP_FLIP_ALLOC, Width) == 32u &&
        offsetof(RKG_DISP_FLIP_ALLOC, Format) == 40u && offsetof(RKG_DISP_FLIP_ALLOC, PreferredSeg) == 48u &&
        offsetof(RKG_DISP_FLIP_ALLOC, Layout) == 60u && offsetof(RKG_DISP_FLIP_ALLOC, ChromaOffset) == 64u &&
        offsetof(RKG_DISP_FLIP_ALLOC, Stereo) == 72u && offsetof(RKG_DISP_FLIP_ALLOC, RightOffset) == 80u,
        "分配记录快照 88 字节，字段偏移与 dispout_scan_k.h 的编译期核对相同（色度起点在 64，立体位在 72，右视图起点在 80）");
  Check(sizeof(RKG_DISP_DFLIP_MODE) == 20u, "核对输入 5 × 32 位，与 dispout_scan_k.h 的编译期核对同布局");
  Check(HT_FLIP_STD_PRIMARY == 1u && HT_FLIP_CLASS_MAIN == 0u && HT_FLIP_CLASS_DISPLAYABLE == 1u &&
        HT_FLIP_CLASS_OTHER == 2u && HT_DFLIP_R_RECORD == 1u && HT_DFLIP_R_10BIT_LINEAR == 7u &&
        HT_DFLIP_R_10BIT_WINDOW == 8u && HT_DFLIP_R_COUNT == 9u,
        "分类 0/1/2、原因码 1…8、标准分配类型 1（与 SDK 的 SHAREDPRIMARYSURFACE 一致）");
  Check(RKG_ALLOC_PRIV_F_SCANOUT == 0x0008u && RKG_ALLOC_PRIV_F_DISPLAYABLE == 0x0020u,
        "契约头：F_SCANOUT 0x0008、F_DISPLAYABLE 0x0020");

  // 色度起点：NV12 解码表面 1920x1080 行距 2048 的色度平面起点。带 BIND_DECODER 时亮度高度按 64 对齐，
  // 色度起点 = 2048 × 1088 = 0x220000（与 yuv_expect.out 的"NV12 1920x1080 decoder pitch 2048"同一取值）。
  // 快照的这个字段原样取自分配记录 RKG_ALLOC.ChromaOffset，叠加窗口的色度地址与整块长度的核对都用它。
  {
    RKG_SURF_YUV_LAYOUT L;

    RkgSurfYuvLayout(RKG_DXGI_NV12, 1920u, 1080u, 2048u, RKG_SURF_BIND_DECODER, &L);
    A = HtDfAlloc(1920u, 1080u, 2048u, RKG_D3DFMT_NV12);
    A.ChromaOffset = L.ChromaOffset;
    Check(L.ChromaOffset == 0x220000ull && L.Total == 3342336ull && A.ChromaOffset == 0x220000ull &&
          offsetof(RKG_DISP_FLIP_ALLOC, ChromaOffset) == 64u,
          "NV12 解码表面 1920x1080 行距 2048：色度起点 0x220000（2048 × 1088），快照原样带出");
  }

  // RkgDispCalcMpoAllocScannable：段集合含光圈段（段号 1）才回 1。
  A = HtDfAlloc(1920u, 1080u, 7680u, 21u);
  A.SegSet = 0u;
  Check(RkgDispCalcMpoAllocScannable(&A) == 0u, "段集合 0 → 不能按物理地址上屏");
  A.SegSet = RKG_DISP_SEG_APERTURE_SET;
  Check(RkgDispCalcMpoAllocScannable(&A) == 1u, "段集合 0x1（含光圈段）→ 能上屏");
  memset(&A, 0, sizeof(A));
  Check(RkgDispCalcMpoAllocScannable(&A) == 0u && RkgDispCalcMpoAllocScannable(NULL) == 0u,
        "段集合 0 与入参为空 → 0");

  // 分类函数的逐项输入
  Check(RkgDispCalcFlipClass(HT_FLIP_STD_PRIMARY, 0u, 0u) == HT_FLIP_CLASS_MAIN, "标准分配 SHAREDPRIMARYSURFACE → 主表面");
  Check(RkgDispCalcFlipClass(0u, RKG_ALLOC_PRIV_F_SCANOUT, 0u) == HT_FLIP_CLASS_MAIN, "F_SCANOUT → 主表面");
  Check(RkgDispCalcFlipClass(0u, RKG_ALLOC_PRIV_F_DISPLAYABLE, 0u) == HT_FLIP_CLASS_DISPLAYABLE, "F_DISPLAYABLE → 可显示分配");
  Check(RkgDispCalcFlipClass(0u, 0u, 0u) == HT_FLIP_CLASS_OTHER, "没有标志的普通分配 → 其它");
  Check(RkgDispCalcFlipClass(0u, RKG_ALLOC_PRIV_F_SCANOUT | RKG_ALLOC_PRIV_F_DISPLAYABLE, 0u) == HT_FLIP_CLASS_MAIN,
        "主表面与可显示标志同时带 → 主表面（优先级高）");
  Check(RkgDispCalcFlipClass(HT_FLIP_STD_PRIMARY, RKG_ALLOC_PRIV_F_DISPLAYABLE, 0u) == HT_FLIP_CLASS_MAIN,
        "标准主表面加可显示标志 → 主表面");
  Check(RkgDispCalcFlipClass(0u, RKG_ALLOC_PRIV_F_DISPLAYABLE, 87u) == HT_FLIP_CLASS_DISPLAYABLE,
        "共享表面（Surf = DXGI B8G8R8A8 87）带可显示标志 → 可显示分配（Surf 不改分类）");
  Check(RkgDispCalcFlipClass(2u, 0u, 0u) == HT_FLIP_CLASS_OTHER, "其它标准分配（影子表面 2）→ 其它");

  // 板上原值：提交模式 + dwm 主表面（1920x1080 / 7680 / 21）必须判兼容
  A = HtDfAlloc(1920u, 1080u, 7680u, 21u);
  A.StdType = HT_FLIP_STD_PRIMARY;
  A.PreferredSeg = 2u;
  A.SegSet = 0x2u;
  Check(RkgDispCalcFlipClass(A.StdType, A.PrivFlags, A.Surf) == HT_FLIP_CLASS_MAIN &&
        HtDfAllocIs(&HtDfBoardMode, &A, HT_FLIP_CLASS_MAIN, HT_DFLIP_R_OK),
        "板上主表面记录：type 1、1920x1080、fmt 21、pitch 7680 → 主表面且兼容 "
        "[板上: logs/board/20261021-s1187/board-copy/kernel-21-31s.log:427]");
  A = HtDfAlloc(1920u, 1080u, 7680u, 21u);
  Check(HtDfAllocIs(&HtDfBoardMode, &A, HT_FLIP_CLASS_MAIN, HT_DFLIP_R_OK),
        "板上 dwm 主表面：1920x1080 / pitch 7680 / fmt 21，与提交模式同 → 兼容 [板上: black-collect.txt:336]");
  Check(HtDfAllocIs(&HtDfBoardMode, &A, HT_FLIP_CLASS_OTHER, HT_DFLIP_R_OK),
        "板上 dwm 交换链缓冲（B8G8R8A8 → fmt 21、pitch 7680）→ 兼容 [板上: legacy-dwm-d3d10umd-1592.log:525-529]");
  Check(HtDfAllocIs(&HtDfBoardMode, &A, HT_FLIP_CLASS_DISPLAYABLE, HT_DFLIP_R_OK),
        "板上可显示翻页缓冲（MiscFlags 0x20002；分配 1920x1080 / 7680 / 21）→ 兼容 [板上: presentcaps-s1-console.txt:122-123]");

  // 同尺寸同格式：主表面、可显示、其它三种分类都兼容
  Check(HtDfAllocIs(&HtDfBoardMode, &A, HT_FLIP_CLASS_DISPLAYABLE, HT_DFLIP_R_OK), "同宽高行距格式的可显示分配 → 兼容");
  Check(HtDfAllocIs(&HtDfBoardMode, &A, HT_FLIP_CLASS_OTHER, HT_DFLIP_R_OK), "同宽高行距格式的其它分配 → 兼容");

  // 宽、高、行距、格式各差一点
  A.Width = 1921u;
  Check(HtDfAllocIs(&HtDfBoardMode, &A, HT_FLIP_CLASS_MAIN, HT_DFLIP_R_WIDTH), "宽 1921 ≠ 1920 → 宽不同");
  A.Width = 1919u;
  Check(HtDfAllocIs(&HtDfBoardMode, &A, HT_FLIP_CLASS_MAIN, HT_DFLIP_R_WIDTH), "宽 1919 ≠ 1920 → 宽不同");
  A = HtDfAlloc(1920u, 1081u, 7680u, 21u);
  Check(HtDfAllocIs(&HtDfBoardMode, &A, HT_FLIP_CLASS_MAIN, HT_DFLIP_R_HEIGHT), "高 1081 ≠ 1080 → 高不同");
  A = HtDfAlloc(1920u, 1080u, 7681u, 21u);
  Check(HtDfAllocIs(&HtDfBoardMode, &A, HT_FLIP_CLASS_MAIN, HT_DFLIP_R_PITCH), "行距 7681 ≠ 7680 → 行距不同");
  A = HtDfAlloc(1920u, 1080u, 7680u, 22u);
  Check(HtDfAllocIs(&HtDfBoardMode, &A, HT_FLIP_CLASS_MAIN, HT_DFLIP_R_FORMAT), "格式 22 ≠ 提交模式 21 → 格式不同");

  // ---- 10 位主表面：格式 31 加 AFBC 且桌面窗口是 Cluster 才放行；线性 31 与格式 35 降级 ----
  // 1920×1080 的 AFBC 行距 = Wb × 64 = 120 × 64 = 7680，与板上提交模式的行距同值。
  A = HtDfAlloc(1920u, 1080u, 7680u, HT_FMT_10BIT);
  A.Layout = RKG_DISP_LAYOUT_AFBC;
  Check(HtDfAllocWinIs(&HtDfBoardMode, &A, HT_FLIP_CLASS_MAIN, RKG_DISP_WIN_CLUSTER1, HT_DFLIP_R_OK),
        "10-bit AFBC on a cluster1 desktop: ok");
  Check(HtDfAllocWinIs(&HtDfBoardMode, &A, HT_FLIP_CLASS_MAIN, RKG_DISP_WIN_CLUSTER2, HT_DFLIP_R_OK),
        "10-bit AFBC on a cluster2 desktop: ok");
  Check(HtDfAllocWinIs(&HtDfBoardMode, &A, HT_FLIP_CLASS_MAIN, RKG_DISP_WIN_CLUSTER3, HT_DFLIP_R_OK),
        "10-bit AFBC on a cluster3 overlay window: ok");
  {
    RKG_DISP_DFLIP_MODE M22 = HtDfBoardMode;

    M22.Format = 22u;
    Check(HtDfAllocWinIs(&M22, &A, HT_FLIP_CLASS_MAIN, RKG_DISP_WIN_CLUSTER1, HT_DFLIP_R_OK),
          "10-bit AFBC with commit mode 22: ok");
  }
  Check(HtDfAllocWinIs(&HtDfBoardMode, &A, HT_FLIP_CLASS_MAIN, RKG_DISP_WIN_ESMART2, HT_DFLIP_R_10BIT_WINDOW),
        "10-bit AFBC on an esmart desktop: downgraded (10-bit afbc needs a cluster window)");
  A.Layout = RKG_DISP_LAYOUT_LINEAR;
  Check(HtDfAllocWinIs(&HtDfBoardMode, &A, HT_FLIP_CLASS_MAIN, RKG_DISP_WIN_CLUSTER1, HT_DFLIP_R_10BIT_LINEAR),
        "10-bit linear on a cluster desktop: downgraded (10-bit linear cannot be scanned)");
  A = HtDfAlloc(1920u, 1080u, 7680u, HT_FMT_10BIT_RB);
  A.Layout = RKG_DISP_LAYOUT_LINEAR;
  Check(HtDfAllocWinIs(&HtDfBoardMode, &A, HT_FLIP_CLASS_MAIN, RKG_DISP_WIN_CLUSTER1, HT_DFLIP_R_10BIT_LINEAR),
        "format 35 (linear standard allocation): downgraded (10-bit linear cannot be scanned)");
  A = HtDfAlloc(1920u, 1080u, 7680u, HT_FMT_10BIT);
  A.Layout = RKG_DISP_LAYOUT_AFBC;
  // 未知窗口取一个不是任何窗口编号的值（与翻页的 RKG_DISP_FLIP_DF_WIN_NONE 同值）：0 是 CLUSTER0，不能表示未知。
  Check(HtDfAllocWinIs(&HtDfBoardMode, &A, HT_FLIP_CLASS_MAIN, 0xFFFFFFFFu, HT_DFLIP_R_10BIT_WINDOW),
        "10-bit AFBC with an unknown desktop window: downgraded");
  Check(HtDfAllocWinIs(&HtDfBoardMode, &A, HT_FLIP_CLASS_MAIN, RKG_DISP_WIN_CLUSTER0, HT_DFLIP_R_OK),
        "10-bit AFBC on cluster0 (window 0, the target 2 desktop): ok");

  // 旋转：可显示分配判不兼容；主表面与其它分配不受影响（dwm 合成旋转）
  A = HtDfAlloc(1920u, 1080u, 7680u, 21u);
  for (Rot = 2u; Rot <= 4u; Rot++) {
    M = HtDfBoardMode;
    M.Rotation = Rot;
    Check(HtDfAllocIs(&M, &A, HT_FLIP_CLASS_DISPLAYABLE, HT_DFLIP_R_ROTATION), "可显示分配 + 路径旋转 90/180/270 → 不兼容");
    Check(HtDfAllocIs(&M, &A, HT_FLIP_CLASS_MAIN, HT_DFLIP_R_OK), "主表面 + 路径旋转 → 仍兼容（dwm 合成旋转）");
    Check(HtDfAllocIs(&M, &A, HT_FLIP_CLASS_OTHER, HT_DFLIP_R_OK), "其它分配 + 路径旋转 → 仍兼容");
  }
  M = HtDfBoardMode;
  M.Rotation = 0u;      // 未初始化：不是 IDENTITY，可显示分配也判不兼容
  Check(HtDfAllocIs(&M, &A, HT_FLIP_CLASS_DISPLAYABLE, HT_DFLIP_R_ROTATION), "旋转值 0（未初始化）也按带旋转处理");

  // 记录未填：宽、高、行距、格式任一为 0 → 记录不可用（不判不兼容）
  A = HtDfAlloc(0u, 1080u, 7680u, 21u);
  Check(HtDfAllocIs(&HtDfBoardMode, &A, HT_FLIP_CLASS_OTHER, HT_DFLIP_R_RECORD), "记录宽为 0 → 记录不可用");
  A = HtDfAlloc(1920u, 0u, 7680u, 21u);
  Check(HtDfAllocIs(&HtDfBoardMode, &A, HT_FLIP_CLASS_OTHER, HT_DFLIP_R_RECORD), "记录高为 0 → 记录不可用");
  A = HtDfAlloc(1920u, 1080u, 0u, 21u);
  Check(HtDfAllocIs(&HtDfBoardMode, &A, HT_FLIP_CLASS_OTHER, HT_DFLIP_R_RECORD), "记录行距为 0 → 记录不可用");
  A = HtDfAlloc(1920u, 1080u, 7680u, 0u);
  Check(HtDfAllocIs(&HtDfBoardMode, &A, HT_FLIP_CLASS_OTHER, HT_DFLIP_R_RECORD), "记录格式为 0 → 记录不可用");
  memset(&A, 0, sizeof(A));
  Check(HtDfAllocIs(&HtDfBoardMode, &A, HT_FLIP_CLASS_OTHER, HT_DFLIP_R_RECORD),
        "句柄为空时调用点给的零记录（宽高行距格式全 0）→ 记录不可用");

  // 入参为空
  A = HtDfAlloc(1920u, 1080u, 7680u, 21u);
  Check(RkgDispCalcDirectFlipAlloc(NULL, &A, HT_FLIP_CLASS_MAIN, RKG_DISP_WIN_ESMART2) == HT_DFLIP_R_RECORD &&
        RkgDispCalcDirectFlipAlloc(&HtDfBoardMode, NULL, HT_FLIP_CLASS_MAIN, RKG_DISP_WIN_ESMART2) == HT_DFLIP_R_RECORD,
        "入参为空 → 记录不可用");

  // 名字与计数格后缀
  Check(strcmp(RkgDispCalcFlipClassName(HT_FLIP_CLASS_MAIN), "dwm primary surface") == 0 &&
        strcmp(RkgDispCalcFlipClassName(HT_FLIP_CLASS_DISPLAYABLE), "displayable allocation") == 0 &&
        strcmp(RkgDispCalcFlipClassName(HT_FLIP_CLASS_OTHER), "other") == 0 &&
        strcmp(RkgDispCalcFlipClassName(99u), "other") == 0,
        "分类名：dwm primary surface / displayable allocation / other");
  Check(strcmp(RkgDispCalcFlipDownReasonName(HT_DFLIP_R_OK), "ok") == 0 &&
        strcmp(RkgDispCalcFlipDownReasonName(HT_DFLIP_R_RECORD), "allocation record is not usable") == 0 &&
        strcmp(RkgDispCalcFlipDownReasonName(HT_DFLIP_R_WIDTH), "allocation width differs from the committed mode") == 0 &&
        strcmp(RkgDispCalcFlipDownReasonName(HT_DFLIP_R_ROTATION), "displayable allocation with a rotated path") == 0 &&
        strcmp(RkgDispCalcFlipDownReasonName(HT_DFLIP_R_10BIT_LINEAR), "10-bit linear cannot be scanned") == 0 &&
        strcmp(RkgDispCalcFlipDownReasonName(HT_DFLIP_R_10BIT_WINDOW), "10-bit afbc needs a cluster window") == 0 &&
        strcmp(RkgDispCalcFlipDownReasonName(99u), "unknown") == 0,
        "降级原因名：ok / record / width / rotation / 10-bit / unknown（英文）");
  Check(strcmp(RkgDispCalcFlipDownKey(HT_DFLIP_R_RECORD), "record") == 0 &&
        strcmp(RkgDispCalcFlipDownKey(HT_DFLIP_R_WIDTH), "width") == 0 &&
        strcmp(RkgDispCalcFlipDownKey(HT_DFLIP_R_HEIGHT), "height") == 0 &&
        strcmp(RkgDispCalcFlipDownKey(HT_DFLIP_R_PITCH), "pitch") == 0 &&
        strcmp(RkgDispCalcFlipDownKey(HT_DFLIP_R_FORMAT), "format") == 0 &&
        strcmp(RkgDispCalcFlipDownKey(HT_DFLIP_R_ROTATION), "rotation") == 0 &&
        strcmp(RkgDispCalcFlipDownKey(HT_DFLIP_R_10BIT_LINEAR), "10bit_linear") == 0 &&
        strcmp(RkgDispCalcFlipDownKey(HT_DFLIP_R_10BIT_WINDOW), "10bit_window") == 0 &&
        strcmp(RkgDispCalcFlipDownKey(HT_DFLIP_R_OK), "unknown") == 0,
        "计数格后缀：downgrade_record / width / height / pitch / format / rotation / 10bit_*");

  // 核对的口径：私有标志 0x21（缺省档 F_DISPLAYABLE|F_NO_CPU_VISIBLE）必须归可显示分配，
  // 不能混进 dwm 主表面——板上停设备计数 flip_dwm_primary 1527 > flip 1521 不是归类错误：flip 按 Present DDI
  // 的标志分类（翻页模型的 Present 不走 Present DDI），flip_* 按翻页 DDI 收到的分配分类（模式切换也计入）。
  Check(RkgDispCalcFlipClass(0u, 0x21u, 87u) == HT_FLIP_CLASS_DISPLAYABLE,
        "板上缺省档共享可显示缓冲（priv 0x21 = F_DISPLAYABLE|F_NO_CPU_VISIBLE、Surf 87）→ 可显示分配 "
        "[板上: logs/board/20261027-s1348/4-umd-dflip-lines.txt:13-15 的 priv flags 0x21]");
  Check(RkgDispCalcFlipClass(0u, 0x20u, 87u) == HT_FLIP_CLASS_DISPLAYABLE,
        "对照档（priv 0x20）→ 可显示分配（同上）");
  Check(RkgDispCalcFlipClass(0u, 0x8u, 0u) == HT_FLIP_CLASS_MAIN,
        "dwm 主表面（priv 0x8 = F_SCANOUT）→ 主表面 [板上: logs/board/20261026-pkg2337/2b-w8-1080.txt:113 的 priv flags 8]");
}


// =====================================================================================================================
// DSP-PRES-IFLIP fliptrace：翻页诊断的纯函数——记录填充、类别转变判定、分类名（含 rejected）。
//   记录结构取 dispout_calc.h 的 RKG_DISP_FLIP_TRACE_ENTRY，布局由 Check 钉住；记录标志位 RKG_DISP_FLIP_TF_* 在
//   带内核头的 dispout_diagout.h（只由 dispout.h 包含），本文件包含不了，下面按数值写一份。
//   板上原值：
//     * 应用的共享可显示缓冲：priv 0x21、普通分配（StdType 0）、只放第 2 段（SegSet 0x2）、驻留段 2；
//     * dwm 主表面：标准分配 type 1 / F_SCANOUT、段 2。
// =====================================================================================================================
#define HT_FLIP_TF_PERFRAME   0x01u
#define HT_FLIP_TF_IFEX       0x02u
#define HT_FLIP_TF_DOWNGRADE  0x04u
#define HT_FLIP_TF_NORECORD   0x08u
#define HT_FLIP_TF_REJECT     0x10u


void
TestFlipTrace (void)
{
  RKG_DISP_FLIP_TRACE_ENTRY E;
  RKG_DISP_FLIP_ALLOC     A;
  uint8_t             Flags;

  Section("DSP-PRES-IFLIP fliptrace");

  // 记录布局钉住（40 字节：前 32 字节与只记层 0 时相同，层号在 32、窗口在 33）
  Check(sizeof(RKG_DISP_FLIP_TRACE_ENTRY) == 40u && offsetof(RKG_DISP_FLIP_TRACE_ENTRY, Handle) == 0u &&
        offsetof(RKG_DISP_FLIP_TRACE_ENTRY, Seq) == 16u && offsetof(RKG_DISP_FLIP_TRACE_ENTRY, Source) == 24u &&
        offsetof(RKG_DISP_FLIP_TRACE_ENTRY, Flags) == 30u && offsetof(RKG_DISP_FLIP_TRACE_ENTRY, SegSet) == 31u &&
        offsetof(RKG_DISP_FLIP_TRACE_ENTRY, Layer) == 32u && offsetof(RKG_DISP_FLIP_TRACE_ENTRY, Window) == 33u,
        "翻页诊断记录 40 字节，字段偏移与 dispout_diagout.h 的编译期核对相同");
  Check(sizeof(RKG_DISP_FLIP_TRANS) == 24u && offsetof(RKG_DISP_FLIP_TRANS, Layer) == 22u &&
        offsetof(RKG_DISP_FLIP_TRANS, Window) == 23u, "转变表条目 24 字节，层号与窗口占原补齐的两字节");
  Check(RKG_DISP_FLIP_TRACE_LAYERS == 3u && RKG_DISP_FLIP_COUNT_CLASSES == 3u && RKG_DISP_FLIP_COUNT_CELLS == 9u,
        "诊断按三层（桌面层加两层叠加层）、每层三类分开记");
  Check(RKG_DISP_FLIP_CLASS_NONE == 0xFFu && RKG_DISP_FLIP_TF_CLASS_REJECT == 0xFEu && HT_FLIP_TF_REJECT == 0x10u,
        "占位分类 NONE 0xFF、REJECT 0xFE、拒绝位 0x10（与 dispout_diagout.h 一致）");

  // 板上原值：应用的共享可显示缓冲（priv 0x21、SegSet 0x2、驻留段 2）→ 可显示分配的记录
  A = HtDfAlloc(1920u, 1080u, 7680u, 21u);
  A.PrivFlags = 0x21u;
  A.SegSet = 0x2u;
  A.ResSeg = 2u;
  A.OwnerPid = 6048ull;                     // 板上缺省 -dflip 那次的进程号（4-umd-dflip-lines.txt 的日志名）
  Flags = HT_FLIP_TF_PERFRAME | HT_FLIP_TF_IFEX;
  memset(&E, 0, sizeof(E));
  RkgDispCalcFlipTraceFill(&E, 42u, 0xFFFF0021ABCDull, 0x00000000D6C20000ull, 6048u, 0u, 0u, RKG_DISP_WIN_CLUSTER1,
                           RkgDispCalcFlipClass(A.StdType, A.PrivFlags, A.Surf), &A, Flags);
  Check(E.Seq == 42u && E.Handle == 0xFFFF0021ABCDull && E.Pa == 0xD6C20000ull && E.OwnerPid == 6048u &&
        E.Source == 0u && E.Class == HT_FLIP_CLASS_DISPLAYABLE && E.PrivFlags == 0x21u && E.StdType == 0u &&
        E.ResSeg == 2u && E.SegSet == 0x2u && E.Flags == Flags && E.Layer == 0u && E.Window == RKG_DISP_WIN_CLUSTER1,
        "板上缺省档应用缓冲（priv 0x21、只放段 2、驻留段 2）→ 记录逐字段填对，分类可显示 "
        "[板上: logs/board/20261027-s1348/4-umd-dflip-lines.txt:13-15]");

  // 板上原值：dwm 主表面（标准分配 type 1、段 2）→ 主表面的记录
  A = HtDfAlloc(1920u, 1080u, 7680u, 21u);
  A.StdType = HT_FLIP_STD_PRIMARY;
  A.SegSet = 0x2u;
  A.ResSeg = 2u;
  memset(&E, 0, sizeof(E));
  RkgDispCalcFlipTraceFill(&E, 43u, 0xFFFF0008ull, 0xD6C40000ull, 1492u, 0u, 0u, RKG_DISP_WIN_CLUSTER1,
                           RkgDispCalcFlipClass(A.StdType, A.PrivFlags, A.Surf), &A, HT_FLIP_TF_PERFRAME);
  Check(E.Class == HT_FLIP_CLASS_MAIN && E.PrivFlags == 0u && E.StdType == 1u && E.ResSeg == 2u && E.SegSet == 0x2u,
        "板上 dwm 主表面（type 1、段 2）→ 主表面记录 [板上: logs/board/20261021-s1187/kernel-21-31s.log:427]");

  // 拒绝路径：没有分配记录（在按分配核对之前就被拒）→ 私有标志 / 标准类型 / 段全 0
  memset(&E, 0, sizeof(E));
  memset(&E, 0xA5, sizeof(E));
  RkgDispCalcFlipTraceFill(&E, 44u, 0u, 0xD6C60000ull, 0u, 1u, 0u, 0u, RKG_DISP_FLIP_TF_CLASS_REJECT, NULL,
                           HT_FLIP_TF_REJECT);
  Check(E.Class == RKG_DISP_FLIP_TF_CLASS_REJECT && E.PrivFlags == 0u && E.StdType == 0u && E.ResSeg == 0u &&
        E.SegSet == 0u && E.Flags == HT_FLIP_TF_REJECT && E.Source == 1u && E.Layer == 0u && E.Window == 0u &&
        E.Pad[0] == 0u && E.Pad[5] == 0u,
        "拒绝路径（记录指针空）→ 标志 / 段字段全 0，分类占位 rejected，层 0、窗口 0，补齐字节清 0");

  // 状态位并集（每帧 + 降级 + 记录读不到同一条上也行）
  memset(&E, 0, sizeof(E));
  A = HtDfAlloc(1280u, 720u, 5120u, 21u);
  A.PrivFlags = 0x21u;
  RkgDispCalcFlipTraceFill(&E, 45u, 1u, 2u, 3u, 0u, 0u, 0u, HT_FLIP_CLASS_DISPLAYABLE, &A,
                           HT_FLIP_TF_PERFRAME | HT_FLIP_TF_DOWNGRADE | HT_FLIP_TF_NORECORD);
  Check(E.Flags == (HT_FLIP_TF_PERFRAME | HT_FLIP_TF_DOWNGRADE | HT_FLIP_TF_NORECORD),
        "状态位并集照原样记（每帧 + 降级 + 记录读不到）");

  // 入参空：一条不写（不崩）
  RkgDispCalcFlipTraceFill(NULL, 1u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, NULL, 0u);

  // 开发板实测（primary 档 -dflip 的停设备日志）：应用缓冲在叠加层 1 上翻页——
  //   "disp.mpo: flip3 source 0 pass #256 plane 0: layer 1 enabled 1 (InputFlags 0x15) Flags 0x0 window CLUSTER3,
  //    ctx 1 seg 2 alloc ffffaa8d240c4e20"，分配私有标志 0x21（primary 档的可显示缓冲）。
  A = HtDfAlloc(1920u, 1080u, 7680u, 21u);
  A.PrivFlags = 0x21u;
  A.SegSet = 0x2u;
  A.ResSeg = 2u;
  memset(&E, 0, sizeof(E));
  RkgDispCalcFlipTraceFill(&E, 300u, 0xFFFFAA8D240C4E20ull, 0xD7400000ull, 0u, 0u, 1u, RKG_DISP_WIN_CLUSTER3,
                           RkgDispCalcFlipClass(A.StdType, A.PrivFlags, A.Surf), &A, HT_FLIP_TF_PERFRAME);
  Check(E.Class == HT_FLIP_CLASS_DISPLAYABLE && E.Layer == 1u && E.Window == RKG_DISP_WIN_CLUSTER3 && E.Window == 7u &&
        E.Handle == 0xFFFFAA8D240C4E20ull && E.PrivFlags == 0x21u && E.SegSet == 0x2u && E.Source == 0u,
        "开发板实测叠加层 1、窗口 CLUSTER3、段 2、priv 0x21（flip3 pass #256，alloc ffffaa8d240c4e20）→ 可显示分配，"
        "层号 1，窗口 CLUSTER3");

  // 开发板实测（同一次的转储 trace #1）：层 0 的 dwm 主表面——"source 0 class dwm primary surface, handle
  // ffffaa8d240a4080, priv 0x8, std 0, segset 0x2, resseg 0, owner 0, flags 0x01 per-frame, pa 00000000d71f9000"。
  A = HtDfAlloc(1920u, 1080u, 7680u, 21u);
  A.PrivFlags = 0x8u;
  A.SegSet = 0x2u;
  A.ResSeg = 0u;
  memset(&E, 0, sizeof(E));
  RkgDispCalcFlipTraceFill(&E, 1u, 0xFFFFAA8D240A4080ull, 0xD71F9000ull, 0u, 0u, 0u, RKG_DISP_WIN_CLUSTER1,
                           RkgDispCalcFlipClass(A.StdType, A.PrivFlags, A.Surf), &A, HT_FLIP_TF_PERFRAME);
  Check(E.Class == HT_FLIP_CLASS_MAIN && E.Layer == 0u && E.PrivFlags == 0x8u && E.StdType == 0u && E.SegSet == 0x2u &&
        E.ResSeg == 0u && E.Flags == HT_FLIP_TF_PERFRAME && E.Pa == 0xD71F9000ull,
        "开发板实测层 0、priv 0x8 的 dwm 主表面（trace #1）→ 主表面，层号 0（现有行为不变）");

  // 类别转变：第一笔（NONE → 当前）、真转变记；同分类连续不记——直接翻转发生 = 主表面 → 可显示分配
  Check(RkgDispCalcFlipTransRecord(RKG_DISP_FLIP_CLASS_NONE, HT_FLIP_CLASS_MAIN) == 1u,
        "该源第一笔（NONE → 主表面）→ 记转变");
  Check(RkgDispCalcFlipTransRecord(HT_FLIP_CLASS_MAIN, HT_FLIP_CLASS_MAIN) == 0u,
        "dwm 连续合成（主表面 → 主表面）→ 不记");
  Check(RkgDispCalcFlipTransRecord(HT_FLIP_CLASS_MAIN, HT_FLIP_CLASS_DISPLAYABLE) == 1u,
        "直接翻转发生（主表面 → 可显示分配）→ 记转变");
  Check(RkgDispCalcFlipTransRecord(HT_FLIP_CLASS_DISPLAYABLE, HT_FLIP_CLASS_MAIN) == 1u,
        "退出直接翻转（可显示分配 → 主表面）→ 记转变");
  Check(RkgDispCalcFlipTransRecord(RKG_DISP_FLIP_CLASS_NONE, RKG_DISP_FLIP_CLASS_NONE) == 0u, "NONE → NONE → 不记");

  // 按（源、层）分别判转变（照 dispout_flip.c 的 RkgDispFlipTraceRecord：层 0 的上一个分类初值 NONE，叠加层存
  // "分类 + 1"、初值 0）。同一源先层 0 主表面、再层 1 可显示分配、再层 1 可显示分配、再层 0 主表面。
  {
    uint32_t Last0 = RKG_DISP_FLIP_CLASS_NONE;   // 层 0：RkgDispCreate 初始化成 NONE
    uint32_t Last1 = 0u;                         // 层 1：RKG_DISP 整块清零
    uint32_t Prev;
    uint32_t Trans = 0u;
    int      Ok = 1;

    // 1. 层 0 主表面：第一条转变，转储写 "other -> dwm primary surface"（开发板实测 trace trans #1 的原文）
    Prev = Last0;
    if (RkgDispCalcFlipTransRecord(Prev, HT_FLIP_CLASS_MAIN) != 1u ||
        strcmp(RkgDispCalcFlipTransPrevName(0u, Prev), "other") != 0 ||
        strcmp(RkgDispCalcFlipTraceClassName(HT_FLIP_CLASS_MAIN), "dwm primary surface") != 0) {
      Ok = 0;
    }
    Trans++;
    Last0 = HT_FLIP_CLASS_MAIN;
    // 2. 层 1 可显示分配：层 1 自己的第一条转变，转储写 "none -> displayable allocation"
    Prev = RkgDispCalcFlipOvLastPrev(Last1);
    if (Prev != RKG_DISP_FLIP_CLASS_NONE || RkgDispCalcFlipTransRecord(Prev, HT_FLIP_CLASS_DISPLAYABLE) != 1u ||
        strcmp(RkgDispCalcFlipTransPrevName(1u, Prev), "none") != 0 ||
        strcmp(RkgDispCalcFlipTraceClassName(HT_FLIP_CLASS_DISPLAYABLE), "displayable allocation") != 0) {
      Ok = 0;
    }
    Trans++;
    Last1 = RkgDispCalcFlipOvLastStore(HT_FLIP_CLASS_DISPLAYABLE);
    // 3. 层 1 再翻可显示分配：不记
    Prev = RkgDispCalcFlipOvLastPrev(Last1);
    if (Prev != HT_FLIP_CLASS_DISPLAYABLE || RkgDispCalcFlipTransRecord(Prev, HT_FLIP_CLASS_DISPLAYABLE) != 0u) {
      Ok = 0;
    }
    // 4. 层 0 再翻主表面：层 1 的转变不影响层 0，不记
    if (RkgDispCalcFlipTransRecord(Last0, HT_FLIP_CLASS_MAIN) != 0u) {
      Ok = 0;
    }
    Check(Ok && Trans == 2u, "同一源先层 0 主表面、再层 1 可显示分配 → 两条转变：层 0 other -> dwm primary surface，"
          "层 1 none -> displayable allocation；之后同层同类不再记");
  }
  Check(RkgDispCalcFlipOvLastStore(HT_FLIP_CLASS_MAIN) == 1u && RkgDispCalcFlipOvLastPrev(1u) == HT_FLIP_CLASS_MAIN &&
        RkgDispCalcFlipOvLastPrev(3u) == HT_FLIP_CLASS_OTHER && RkgDispCalcFlipOvLastPrev(0u) == RKG_DISP_FLIP_CLASS_NONE,
        "叠加层上一个分类的存放：存 分类 + 1，0 = 还没有");
  Check(strcmp(RkgDispCalcFlipTransPrevName(2u, HT_FLIP_CLASS_MAIN), "dwm primary surface") == 0 &&
        strcmp(RkgDispCalcFlipTransPrevName(0u, HT_FLIP_CLASS_DISPLAYABLE), "displayable allocation") == 0,
        "上一个分类不是 NONE 时，各层的名字相同");

  // 停设备的 "disp flip counts" 行：开发板实测两次 -dflip 都没有 Present 调用（没有 disp present counts 行），
  // DxgKrnl 事件 IndependentFlip 324 次；层 0 转储 85 条 dwm 主表面。行的取值不含 Present 调用次数，开关开着就写。
  {
    uint32_t L0[RKG_DISP_FLIP_COUNT_CLASSES] = { 85u, 0u, 0u };
    uint32_t Ov[RKG_DISP_FLIP_TRACE_LAYERS - 1u][RKG_DISP_FLIP_COUNT_CLASSES] = { { 0u, 324u, 0u }, { 0u, 0u, 0u } };
    uint32_t Out[RKG_DISP_FLIP_COUNT_CELLS];
    uint32_t i;
    int      Zero = 1;

    Check(RkgDispCalcFlipCountsLine(1u, L0, Ov, Out) == 1u && Out[0] == 85u && Out[1] == 0u && Out[4] == 324u &&
          Out[3] == 0u && Out[8] == 0u,
          "开发板实测 PresentCalls 为 0、叠加层可显示 324、层 0 主表面 85 → 计数行照样写出，层 1 可显示格 324");
    Check(strcmp(RkgDispCalcFlipCountKey(0u), "layer0_dwm_primary") == 0 &&
          strcmp(RkgDispCalcFlipCountKey(1u), "layer0_displayable") == 0 &&
          strcmp(RkgDispCalcFlipCountKey(4u), "layer1_displayable") == 0 &&
          strcmp(RkgDispCalcFlipCountKey(8u), "layer2_other") == 0 &&
          strcmp(RkgDispCalcFlipCountKey(9u), "unknown") == 0,
          "计数行格名：layerN_dwm_primary / layerN_displayable / layerN_other，越界 unknown");
    memset(Out, 0xA5, sizeof(Out));
    Check(RkgDispCalcFlipCountsLine(0u, L0, Ov, Out) == 0u, "翻页诊断关 → 不写计数行");
    for (i = 0; i < RKG_DISP_FLIP_COUNT_CELLS; i++) {
      if (Out[i] != 0u) {
        Zero = 0;
      }
    }
    Check(Zero, "翻页诊断关 → 九格全 0");
    Check(RkgDispCalcFlipCountsLine(1u, NULL, Ov, Out) == 0u && RkgDispCalcFlipCountsLine(1u, L0, Ov, NULL) == 0u,
          "入参空 → 不写（不崩）");
  }

  // 分类名（含拒绝占位；未知照打 other）
  Check(strcmp(RkgDispCalcFlipTraceClassName(RKG_DISP_FLIP_TF_CLASS_REJECT), "rejected") == 0 &&
        strcmp(RkgDispCalcFlipTraceClassName(HT_FLIP_CLASS_MAIN), "dwm primary surface") == 0 &&
        strcmp(RkgDispCalcFlipTraceClassName(HT_FLIP_CLASS_DISPLAYABLE), "displayable allocation") == 0 &&
        strcmp(RkgDispCalcFlipTraceClassName(99u), "other") == 0,
        "转储分类名：rejected / dwm primary surface / displayable allocation / other");
}
