// dispout_mpo.c：多平面叠加的两个显示 DDI（能力查询与第 3 版核对）、开关 Mpo 的三档处置与启动日志。
// 文档：DSP-MPO-CHECK、DSP-MPO-POOL
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 纯函数的判据见 docs/display/mpo/caps-check/design.md，图层池见 docs/display/mpo/layer-pool/design.md。
// 本文件做五件事：
//   1. 能力查询：按本源的平面数填 DXGKARG_GETMULTIPLANEOVERLAYCAPS（开关 Mpo 为 0 时每源一个平面），每源计数并限频写返回的六个字段；
//   2. 核对：把第 3 版的平面表原值搬进纯结构，按源分组交给 RkgDispCalcMpoCheck3Groups；拒绝时写源、平面序号、字段与取值；
//      每次调用按源记调用、放行与拒绝；被拒时另按平面写一行取证（层号、窗口、格式、布局、分配句柄、建立进程号与资源
//      种类），放行时限频写系统给的平面属性与同几项；
//   3. 启动日志：写开关的取值与来源，以及每个口池的窗口、槽、混合器与不可用原因；
//   4. 探查档的自退出：开关为 2 时本次加载一发生超时恢复，就把开关改回 0 并刷盘；
//   5. 图层池的启用与撤回（文件末尾）：启用只做一次性写（Esmart 的窗口延迟），撤回时关窗口，读通道号与总线号不写回。
// 被拒、不等确认的一笔把层 0 记成已生效（RkgDispFlipRefuseMark、RkgDispFlipRefuseMarkPlan）也在本文件，翻页本体
// （dispout_flip.c）与多平面入口的拒绝路径共用。
// 叠加窗口的身份（读通道号、总线号）、内容与开关窗口归每帧翻页的写表与完成上报。
#include "wddmif.h"
#include "surfdesc.h"       // RKG_D3DFMT_NV12 / P010 / YUY2：写表按分配格式选 YUV 的 14 笔那一张
#include "dispout.h"
#include "dispout_mpo.h"
#include "vopmmu.h"         // 就绪位与光圈的 IOVA 规划：就绪时平面地址按光圈核对

// 写表只区分 RGB 与非 RGB，它那一份 RGB 的取值必须与 dispout.h 的相同。
C_ASSERT(RKG_DISP_MPO_WIRE_RGB == RKG_DISP_WIRE_RGB);
// 平面分配的布局在纯头里有一份副本（dispout_mpo.h 不包含 dispout.h）：核对按布局判 AFBC 平面只许 Cluster 窗口、
// 写表按布局选 AFBC 的 20 笔，两处取值不同就会把 AFBC 平面按线性写下去。
C_ASSERT(RKG_DISP_MPO_LAYOUT_LINEAR == RKG_DISP_LAYOUT_LINEAR);
C_ASSERT(RKG_DISP_MPO_LAYOUT_AFBC == RKG_DISP_LAYOUT_AFBC);
// YUV 平面那三行的分配格式必须与分配记录的格式同值：写表按分配格式选 14 笔那张表，两处不同就会把 YUV 平面
// 当成 RGB 写。
C_ASSERT(RKG_DISP_MPO_FMT_NV12 == RKG_D3DFMT_NV12);
C_ASSERT(RKG_DISP_MPO_FMT_P010 == RKG_D3DFMT_P010);
C_ASSERT(RKG_DISP_MPO_FMT_YUY2 == RKG_D3DFMT_YUY2);

// 核对 DDI 的局部数组按两个源、每组三个平面留（Planes/Global 按 RKG_DISP_MPO_MAX_PLANES × 源数）。
// 源数在 dispout_mpo.h 里有一份副本（那个头不含 dispout.h），这里钉住它不超过 dispout.h 的 RKG_DISP_SRC_COUNT：
// 数组按下标、循环按计数，副本比分出去就会越界。两个屏幕源的叠加平面在这里处理；源 2（DP）没有叠加平面，
// 核对的入口、逐平面源号与合成后参数的源号（RkgDispMpoCheck3Body、RkgDispMpoPostCompTake）都按
// RKG_DISP_MPO_SRC_COUNT 判为越界并写原因，所以副本不跟着源数涨。
typedef char rkg_disp_mpo_src_count_must_not_exceed_dispout_h[(RKG_DISP_MPO_SRC_COUNT <= RKG_DISP_SRC_COUNT) ? 1 : -1];

// 0xE03 末尾那一块的大小由 gpudiag 按偏移读，这里钉住它与 dispout.h 注释里的 104 字节一致。
typedef char rkg_disp_mpo_ddi_state_must_be_352[(sizeof(RKG_DISP_MPO_DDI_STATE) == 352u) ? 1 : -1];

// 翻页日志的一条记录按每口最多三个平面留位（dispout.h 不含本头的常量，照写一份），两处必须相同。
typedef char rkg_disp_mpo_log_planes_must_match[(RKG_DISP_MPO_LOG_PLANES == RKG_DISP_MPO_MAX_PLANES) ? 1 : -1];

// 第 3 版设扫描地址的三个结构在 SDK 头文件里不随 DXGKDDI_INTERFACE_VERSION 变（3.0 与 3.2 档同一份定义，
// [SDK: shared/d3dkmddi.h DXGK_PLANE_SPECIFIC_INPUT_FLAGS、DXGK_MULTIPLANE_OVERLAY_ATTRIBUTES3、
// DXGK_MULTIPLANE_OVERLAY_PLANE3、DXGKARG_SETVIDPNSOURCEADDRESSWITHMULTIPLANEOVERLAY3]，其中只有 WDDM2_x 的条件）。
// 这里按 64 位布局钉住偏移：级别 30 与级别 32 的正式构建都编这一组断言，两档取到的字段位置相同；
// 原始参数行打出的"偏移 4 的 4 字节"就是 LayerIndex 与 PresentId 之间的填充。
C_ASSERT(FIELD_OFFSET(DXGK_MULTIPLANE_OVERLAY_PLANE3, LayerIndex) == 0);
C_ASSERT(FIELD_OFFSET(DXGK_MULTIPLANE_OVERLAY_PLANE3, PresentId) == 8);
C_ASSERT(FIELD_OFFSET(DXGK_MULTIPLANE_OVERLAY_PLANE3, InputFlags) == 16);
C_ASSERT(FIELD_OFFSET(DXGK_MULTIPLANE_OVERLAY_PLANE3, OutputFlags) == 20);
C_ASSERT(FIELD_OFFSET(DXGK_MULTIPLANE_OVERLAY_PLANE3, MaxImmediateFlipLine) == 24);
C_ASSERT(FIELD_OFFSET(DXGK_MULTIPLANE_OVERLAY_PLANE3, ContextCount) == 28);
C_ASSERT(FIELD_OFFSET(DXGK_MULTIPLANE_OVERLAY_PLANE3, ppContextData) == 32);
C_ASSERT(FIELD_OFFSET(DXGK_MULTIPLANE_OVERLAY_PLANE3, DriverPrivateDataSize) == 40);
C_ASSERT(FIELD_OFFSET(DXGK_MULTIPLANE_OVERLAY_PLANE3, pDriverPrivateData) == 48);
C_ASSERT(FIELD_OFFSET(DXGK_MULTIPLANE_OVERLAY_PLANE3, PlaneAttributes) == 56);
C_ASSERT(sizeof(DXGK_MULTIPLANE_OVERLAY_PLANE3) == 144);
C_ASSERT(sizeof(DXGK_PLANE_SPECIFIC_INPUT_FLAGS) == 4);
C_ASSERT(FIELD_OFFSET(DXGKARG_SETVIDPNSOURCEADDRESSWITHMULTIPLANEOVERLAY3, InputFlags) == 4);
C_ASSERT(FIELD_OFFSET(DXGKARG_SETVIDPNSOURCEADDRESSWITHMULTIPLANEOVERLAY3, PlaneCount) == 12);
C_ASSERT(FIELD_OFFSET(DXGKARG_SETVIDPNSOURCEADDRESSWITHMULTIPLANEOVERLAY3, ppPlanes) == 16);
C_ASSERT(FIELD_OFFSET(DXGKARG_SETVIDPNSOURCEADDRESSWITHMULTIPLANEOVERLAY3, pPostComposition) == 24);
C_ASSERT(FIELD_OFFSET(DXGKARG_SETVIDPNSOURCEADDRESSWITHMULTIPLANEOVERLAY3, Duration) == 32);
C_ASSERT(FIELD_OFFSET(DXGKARG_SETVIDPNSOURCEADDRESSWITHMULTIPLANEOVERLAY3, pHDRMetaData) == 40);
C_ASSERT(FIELD_OFFSET(DXGKARG_SETVIDPNSOURCEADDRESSWITHMULTIPLANEOVERLAY3, TargetFlipTime) == 48);
C_ASSERT(FIELD_OFFSET(DXGK_PRIMARYCONTEXTDATA, hAllocation) == 8);
C_ASSERT(FIELD_OFFSET(DXGK_PRIMARYCONTEXTDATA, SegmentId) == 16);
C_ASSERT(FIELD_OFFSET(DXGK_PRIMARYCONTEXTDATA, SegmentAddress) == 24);

// 日志与计数的上限。能力查询、核对放行与探测档按 RkgDispCalcMpoLogDue 限频（每源前 8 次、之后每 256 次，
// 见 dispout_mpo.h）；拒绝原因按（源，字段码）去重，字段码的最大值见 RKG_DISP_MPO_F_LAST，
// 数组按 32 格留余量（RKG_DISP 里 MpoRejectCount 的第二维），字段码 0～31 与这 32 格一一对应。
// 不按字段码去重的三个原因各用一份按源的计数（与复制拒绝同一做法）：整次调用因别的源被拒的归属行、求不到端口、
// 源号越界的能力查询。它们与字段码无关，占字段码的格会让同一原因的两条日志互相压掉。
#define RKG_DISP_MPO_REJ_SLOTS     32u
#define RKG_DISP_MPO_PROBE_PLANES  8u   // 探测档一次请求里逐平面打印的上限，超出的只写一行合计

static volatile LONG mMpoOtherRejects[RKG_DISP_SRC_COUNT];    // 归属行的去重
static volatile LONG mMpoNoPortRejects[RKG_DISP_SRC_COUNT];   // 求不到端口的去重
static volatile LONG mMpoBadSourceSeen;                       // 能力查询源号越界的去重

// 逐平面取证行：核对把某个源判为拒绝时，按这一次调用里这个源的每个平面写一行——层号、窗口、格式、布局、分配句柄、
// 建立这块分配的进程号与分配的种类。拒绝行只写第一个不合格的平面，看不出被拒的平面属于谁（dwm 自己的表面还是
// 应用的可显示缓冲），也看不出同一次调用里还有别人的哪个平面；这几项要一次看到才能分清原因。放行行同样写这几项
// （RkgDispMpoPassLog）。
// 每个源前 RKG_DISP_MPO_LOG_FIRST 次拒绝写，之后每 RKG_DISP_MPO_LOG_EVERY 次一次（与放行行同一个限频函数
// RkgDispCalcMpoLogDue）：系统每帧重试同一个拒绝时，前几次的现场留得下来，之后仍能每若干秒看到一次，日志不重复写。
// 常设日志，不另设开关。
static volatile LONG mMpoEvidenceBlocks[RKG_DISP_SRC_COUNT];  // 每个源被判为拒绝的次数（取证行的限频用）

// 每个源上一次核对放行的平面配置键（RkgDispCalcMpoPassKey：平面数与各平面的层号、窗口、格式、颜色空间），0 = 还没
// 放行过。键变了就在限频之外多写一次放行行（RkgDispMpoPassLog）。按源原子交换，两次核对同时进来时最坏多写一行。
// 驱动不卸载而重启设备时这里留着旧键也无妨：设备重启后放行从第 1 次数起，前 8 次照写并刷新键。
static volatile LONG mMpoPassKey[RKG_DISP_SRC_COUNT];

// 只提层 0 的翻页在层 0 的状态改变时写的那一行：日志环的记录种类在 dispout.h 里列了拒绝、通过、集合变化、
// 原始参数与覆盖五种，这一行与它们都不是同一种，种类号在本文件里定。记录字段的用法见写入处
// （RkgDispMpoDeskOnlyPrepare）与写出处（RkgDispMpoFlipLogWrite）。
#define RKG_DISP_MPO_LOG_DESK_ONLY  6u
#define RKG_DISP_MPO_LOG_DESK_GEOM  7u   // 桌面或叠加窗口的实际几何变了（翻页写点与路径换算日志）
// 第 3 版翻页的补充行：层换窗口、关掉不再用的窗口、YUV 平面写进 Esmart 窗口的三项。三种行都用记录里的 Why 写
// 自由文字（"disp.mpo: flip3 source <n> port <p>: <文字>"），写入处见 RkgDispMpoFlipPrepare，写出处见
// RkgDispMpoFlipLogWrite。
#define RKG_DISP_MPO_LOG_NOTE       8u
#define RKG_DISP_MPO_NOTE_LOG_FIRST 32u  // 每口前 32 行写出，之后只计数
#define RKG_DISP_MPO_DESK_GEOM_LOG_FIRST 32u  // 每口前 32 次写出几何行，之后只计数

// 每口补充行（层换窗口、关窗口、YUV 平面）写了多少条：前 RKG_DISP_MPO_NOTE_LOG_FIRST 条写出，之后仅计数。
// Esmart 窗口的开关边沿、YUV 格式与矩阵变化，以及全部平面关闭的首条处置行各自单独判定，不与每帧补充行共用此上限。
// 仅在中断同步里读写。
static volatile LONG RkgDispMpoNoteSeen[RKG_DISP_PORT_COUNT];
static volatile LONG mMpoYuvCfg[RKG_DISP_PORT_COUNT][RKG_DISP_MPO_FLIP_OVERLAYS];
// Esmart 叠加窗口的缩放行（窗口、写表取得的拉伸质量、写进 SCL_CTRL 的值）：每层记上一次写出的三项，三项与上次不同时
// 才算一次变化；每口前 RKG_DISP_MPO_NOTE_LOG_FIRST 次变化写出，之后仅计数。窗口关掉时清记录，再开时计数清零、重新写出。
// 仅在中断同步里读写。
static volatile LONG mMpoSclCfg[RKG_DISP_PORT_COUNT][RKG_DISP_MPO_FLIP_OVERLAYS];
static volatile LONG mMpoSclSeen[RKG_DISP_PORT_COUNT];
// 全部平面关闭处置行的出现次数：按（源，调用分类 4 种，处置类别 RKG_DISP_ALLOFF_DESK_IDLE～KEEP 3 种）分开计数。
static volatile LONG mMpoAllOffSeen[RKG_DISP_SRC_COUNT][4][3];

// 每口层 0 最近一次列在第 3 版平面表里时的状态（RkgDispCalcMpoDeskBlend 的 Layer0：0 不透明、1 预乘 Alpha、
// RKG_DISP_MPO_DESK_HIDDEN 关着）。只提叠加层的翻页沿用它定桌面窗口的混合器。初值按预乘 Alpha：开发板实测系统把桌面放在
// 层 0 时 Blend = 1；叠加层第一次由只提叠加层的翻页打开时，桌面按预乘 Alpha 才不会盖住叠加层（桌面不透明处 Alpha 是
// 0xFF，与不透明的结果相同）。只在中断同步里读写。
static volatile LONG RkgDispMpoLayer0State[RKG_DISP_PORT_COUNT] = { (LONG)RKG_DISP_MPO_BLEND_ALPHA,
                                                                     (LONG)RKG_DISP_MPO_BLEND_ALPHA };

// 每口"只提层 0 的翻页改变了层 0 的状态"的次数：这一行前 RKG_DISP_MPO_FLIP_LOG_FIRST 次写出，之后只计数
// （面板上换层的时机少，前几次足够看清；日志不再增长）。只在中断同步里读写。
static volatile LONG RkgDispMpoDeskOnlySeen[RKG_DISP_PORT_COUNT];

// 层 0 的状态与桌面混合器取值的英文名（日志行用）。不认识的值返回 "unknown"。
static PCSTR
RkgDispMpoLayer0Name (uint32_t State)
{
  if (State == RKG_DISP_MPO_DESK_HIDDEN) {
    return "hidden";
  }
  if (State == RKG_DISP_MPO_BLEND_ALPHA) {
    return "premultiplied";
  }
  return (State == 0u) ? "opaque" : "unknown";
}

// 窗口 CSC 模式的英文名（日志行用，与 yuv_expect.out 的叫法一致）。不认识的值返回 "unknown"。
static PCSTR
RkgDispMpoCscName (uint32_t Csc)
{
  switch (Csc) {
    case RKG_DISP_CSC_BT601L:
      return "bt601l";
    case RKG_DISP_CSC_BT709L:
      return "bt709l";
    case RKG_DISP_CSC_BT601F:
      return "bt601f";
    case RKG_DISP_CSC_BT2020:
      return "bt2020";
    default:
      return "unknown";
  }
}

// 字段码不能越过去重格：新增字段码时改 RKG_DISP_MPO_F_LAST，这里按它比较，号码长到 32 就编不过。
typedef char rkg_disp_mpo_rej_slots_must_cover_the_fields[(RKG_DISP_MPO_F_LAST < RKG_DISP_MPO_REJ_SLOTS) ? 1 : -1];

// ---- 只读寄存器与池 -------------------------------------------------------------------------------------------------
// 读 VOP2 主窗里的一个寄存器的硬件值（经访问层；窗口没映射或偏移越界时返回 0）。窗口块在 Cluster 域关着（PwrPdOff）时不读：
// 返回 0，调用方按"窗口关着"处置（原因行由 RkgDispPwrWindowBlocked 写一次）。
static uint32_t
RkgDispMpoRead (PRKG_DISP Disp, uint32_t Off)
{
  if (Off >= RKG_DISP_VOP2_WIN_BLOCK_FIRST && Off < RKG_DISP_VOP2_WIN_BLOCK_END &&
      RkgDispPwrWindowBlocked(Disp, RKG_DISP_PWR_SKIP_MPO)) {
    return 0;
  }
  return RkgDispVop2ReadReg(Disp, Off);
}

// 按调用方给的 Mpo 值算本口的池。Mpo 单独传：启动日志在开关为 0 时仍按 1 算一遍布局，好把窗口与槽写出来。
// 返回 RKG_DISP_MPO_POOL_*，同时写进 Out->State：能不能启用按回值判，日志按 State 写结论。
// NoTopology 为 1 时不看当前拓扑（DualTarget 固定为 0），两笔取"目标 2 不在已提交拓扑"的划分（RkgDispCalcMpoPoolRegs），
// 只按窗口布局算：给 RkgDispMpoPoolOverlay 用。为 0 时两笔是寄存器现值，能力查询、核对与翻页按现值算。
static uint32_t
RkgDispMpoPoolCalcAs (PRKG_DISP Disp, uint32_t Port, uint32_t Mpo, uint32_t NoTopology, RKG_DISP_MPO_POOL *Out)
{
  RKG_DISP_MPO_POOL_IN   In;
  RKG_DISP_MPO_SPLIT_IN  Si;
  RKG_DISP_MPO_POOL_REGS Regs;

  if (Out == NULL) {
    return RKG_DISP_MPO_POOL_OFF;
  }
  RtlZeroMemory(&In, sizeof(In));
  RtlZeroMemory(&Si, sizeof(Si));
  // 两笔的底是两个共享寄存器最后写入的值；划分另看目标 2 在不在已提交拓扑、开关 DpPort 与第二个口的桌面记录。
  Si.LayerSel = RkgDispVop2OvlRead(Disp, RKG_DISP_VOP2_OVL_LAYER_SEL);
  Si.PortSel = RkgDispVop2OvlRead(Disp, RKG_DISP_VOP2_OVL_PORT_SEL);
  Si.NoTopology = NoTopology;
  Si.DpPort = (Disp != NULL) ? (uint32_t)Disp->DpPort : 0u;
  Si.DeskWin = (Disp != NULL) ? (uint32_t)Disp->Desk.DeskWin[RKG_DISP_PORT1] : 0u;
  Si.DeskCluster = (Disp != NULL) ? (uint32_t)Disp->Desk.DeskCluster : 0u;
  (VOID)RkgDispCalcMpoPoolRegs(&Si, &Regs);
  In.LayerSel = Regs.LayerSel;
  In.PortSel = Regs.PortSel;
  In.Port = Port;
  // 源接两个目标（复制）：同一个源的叠加窗口只有一组，第二个口只报桌面一个平面。按 Tgt[Port].Feed 找本口
  // 扫的那个源，看它的目标位图是否含两个目标。
  if (NoTopology == 0u && Disp != NULL && Port < RKG_DISP_PORT_COUNT) {
    ULONG Feed = Disp->Tgt[Port].Feed;

    if (Feed < RKG_DISP_SRC_COUNT &&
        (Disp->Src[Feed].TargetMask &
         (RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1))) ==
        (RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1))) {
      In.DualTarget = 1u;
    }
  }
  In.HwCursor = (Disp != NULL && Disp->HwCursor != 0) ? 1u : 0u;
  In.Mpo = Mpo;
  In.DeskCluster = (Disp != NULL) ? Disp->Desk.DeskCluster : 0u;
  // 池按"当前桌面窗口"的记录算（第一个口 bit0 换窗成功之后记录才是 CLUSTER2，能力跟着记录走）。
  In.DeskWin = (Disp != NULL && Port < RKG_DISP_PORT_COUNT) ? Disp->Desk.DeskWin[Port] : 0u;
  return RkgDispCalcMpoPool(&In, Out);
}

static uint32_t
RkgDispMpoPoolCalc (PRKG_DISP Disp, uint32_t Port, uint32_t Mpo, RKG_DISP_MPO_POOL *Out)
{
  return RkgDispMpoPoolCalcAs(Disp, Port, Mpo, 0u, Out);
}

// qai.c 用：本口有没有叠加池（池可用、有第一层叠加窗口），有时 *OverlayWin 给第一层叠加窗口（RKG_DISP_WIN_*）。
// 池按窗口布局算，不看当前拓扑（DualTarget 固定为 0）：答案进适配器的硬件事实，用户态在打开适配器时读一次、
// 之后拓扑可以变（复制与扩展互换），答案要在设备的整个生命期里不随拓扑变。两笔因此取"目标 2 不在已提交拓扑"的划分
// （RkgDispCalcMpoPoolRegs），不取寄存器现值：目标 2 进拓扑时 CLUSTER0 回去作它的桌面，第二个口的第一层叠加换成
// ESMART0，按现值回答会让同一桌面上两种缓冲布局并存；按"不在"回答的代价只是那段拓扑里第二个口的 AFBC 应用缓冲由
// dwm 合成，与按现值回答时看到的呈现方式相同。开关为 0、端口号越界、这个口不在 PortMask 里或池只有桌面时返回 0，
// *OverlayWin 写 0。第一层叠加窗口可以是 CLUSTER0（窗口编号就是 0）：有没有池看返回值，调用方不能拿 0 当没有窗口。
// 任意 IRQL（只读寄存器与开关值）。
_Use_decl_annotations_
ULONG
RkgDispMpoPoolOverlay (PRKG_DISP Disp, ULONG Port, ULONG *OverlayWin)
{
  RKG_DISP_MPO_POOL Pool;

  if (OverlayWin != NULL) {
    *OverlayWin = 0;
  }
  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT || (Disp->PortMask & RKG_DISP_PORT_BIT(Port)) == 0) {
    return 0;
  }
  if (RkgDispMpoPoolCalcAs(Disp, Port, Disp->Plane.Mpo, 1u, &Pool) != RKG_DISP_MPO_POOL_OK) {
    return 0;
  }
  if (OverlayWin != NULL) {
    *OverlayWin = (ULONG)Pool.Overlay.Win;
  }
  return 1;
}

// qai.c 用：本口池的平面数。开关为 0、端口号越界或这个口不在 PortMask 里时返回 0。
_Use_decl_annotations_
ULONG
RkgDispMpoPoolPlanes (PRKG_DISP Disp, ULONG Port)
{
  RKG_DISP_MPO_POOL Pool;

  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return 0;
  }
  if ((Disp->PortMask & RKG_DISP_PORT_BIT(Port)) == 0) {
    return 0;
  }
  RkgDispMpoPoolCalc(Disp, Port, Disp->Plane.Mpo, &Pool);
  return (ULONG)Pool.Planes;
}

// 读源所在的端口。源号与端口号不一定同号（开发板两台扩展时第一个口由源 1 提供画面），
// 不能把 VidPnSourceId 当端口号用。按 Tgt[].Feed 找；Feed 全不匹配时用 Src[Source].TargetMask 作为最后的处理。
// FromFeed 非空时返回"端口是不是 Tgt[].Feed 定的"：作为最后处理的那一路的端口可能是上一次提交留下的，能力行据此不再报端口号。
static ULONG
RkgDispMpoSourcePort (PRKG_DISP Disp, ULONG Source, ULONG *FromFeed)
{
  RKG_DISP_MPO_SRC_PORT_IN In;
  RKG_DISP_MPO_SRC_PORT    Out;
  ULONG                    Port;

  if (FromFeed != NULL) {
    *FromFeed = 0u;
  }
  RtlZeroMemory(&In, sizeof(In));
  In.Source = (uint32_t)Source;
  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    In.Feed[Port] = (uint32_t)Disp->Tgt[Port].Feed;
  }
  In.TargetMask = (Source < RKG_DISP_SRC_COUNT) ? (uint32_t)Disp->Src[Source].TargetMask : 0u;
  (VOID)RkgDispCalcMpoSourcePort(&In, &Out);
  if (FromFeed != NULL) {
    *FromFeed = (ULONG)Out.FromFeed;
  }
  return Out.Port;
}

// 源不在两个 HDMI 口的拓扑里（求不到端口）时的日志：对象是源，字段是 Tgt[].Feed 与 TargetMask，取值都写出。仅写第一次。
static VOID
RkgDispMpoNoPort (PRKG_DISP Disp, ULONG Source, PCSTR Where)
{
  LONG  Nth;
  PCSTR Tail;

  // 求不到端口的原因按源去重，不占字段码的格（同一个源可能既有这一条、又有别的拒绝）
  Nth = InterlockedIncrement(&mMpoNoPortRejects[Source]);
  if (Nth == 1) {
    if (Source == RKG_DISP_TGT_DP) {
      Tail = "source 2 feeds target 2 and has no port of its own";
    } else if (RkgDispCalcMpoDpOnlySource((uint32_t)Source, Disp->Src[Source].TargetMask) != 0u) {
      Tail = "the source feeds target 2 (displayport) only and has no overlay pool";
    } else {
      Tail = "the source is not in the topology";
    }
    GpuLog('W', "disp.mpo: %s source %lu has no port: Tgt[0].Feed %lu, Tgt[1].Feed %lu, target mask 0x%lx (Mpo %lu); %s",
           Where, Source, (ULONG)Disp->Tgt[0].Feed, (ULONG)Disp->Tgt[1].Feed,
           (ULONG)Disp->Src[Source].TargetMask, Disp->Plane.Mpo, Tail);
  }
}

// 窗口的英文名（日志用）。池用四个 Esmart 窗口，DeskCluster bit1 = 1 时桌面是 CLUSTER1；
// CLUSTER2、CLUSTER3 随第一个口的换窗与三平面进池。其余回 "none"。
// 名字表只有一份，在纯函数文件里（RkgDispCalcMpoWinLabel，主机单测核对），翻页文件的关窗日志也用它。
static PCSTR
RkgDispMpoWinName (uint32_t Win)
{
  return RkgDispCalcMpoWinLabel(Win);
}

// 核对行里按层写窗口名（定义在核对行那一节）：叠加层没有窗口时写 "none"，不拿编号 0 顶替。
static PCSTR
RkgDispMpoLayerWinName (ULONG Layer, uint32_t Win, const RKG_DISP_MPO_ASSIGN *Asg);

// 层号对应的窗口：层 0 是桌面，层 1、层 2 是池里的两个叠加窗口；其它层号没有窗口（返回 0，核对按窗口对不上拒绝）。
static uint32_t
RkgDispMpoWindowForLayer (const RKG_DISP_MPO_POOL *Pool, uint32_t Layer)
{
  if (Pool == NULL) {
    return 0;
  }
  if (Layer == 0u) {
    return Pool->Desktop.Win;
  }
  if (Layer == 1u) {
    return Pool->Overlay.Win;
  }
  if (Layer == 2u) {
    return Pool->Overlay2.Win;
  }
  return 0;
}

// Mpo 取值的英文说明（启动日志用）。定义外的大于 2 的值按 1 处理。
static PCSTR
RkgDispMpoModeText (ULONG Mpo)
{
  switch (Mpo) {
    case 0u:
      return "off: one plane per source";
    case 1u:
      return "on: overlay planes follow the per-port pool";
    case 2u:
      return "probe: caps follow the pool, check allows one plane";
    default:
      return "unknown value, treated as on";
  }
}

// 启动日志。Mpo 为 0 时布局按 1 算一遍，仍然写出每个口的窗口与槽，行尾注明叠加平面没启用。
_Use_decl_annotations_
VOID
RkgDispMpoStartup (PRKG_DISP Disp, ULONG FromRegistry)
{
  if (Disp == NULL || Disp->GpuDisplay == 0) {
    return;
  }
  // 先把混合槽设为本驱动按"目标 2 不在已提交拓扑"的那一组（VP0 没有槽、VP1 槽 0～3、VP2 槽 4～7，CLUSTER0 归第二个口），
  // 再读两个寄存器算池：这一步在显示上下文建立、接管快照之后、任何点亮之前做一次，下面每口的池与日志因此按新槽区间算。
  // 启动时一定还没有提交过拓扑，目标 2 不在；DpPort 为 0 也一样（这个开关只表示目标 2 永不进拓扑）。
  RkgDispVpSlotsSplitApply(Disp);
  GpuLog('I', "disp.mpo: Mpo %lu (%s): %s", Disp->Plane.Mpo, (FromRegistry != 0) ? "registry" : "default",
         RkgDispMpoModeText(Disp->Plane.Mpo));
  RkgDispMpoPoolLogPorts(Disp);
}

// 按池再写一遍每个口的结论行（格式与启动那一行相同）。混合槽划分或 CLUSTER0 的归属改过之后池与层的数目跟着两个共享
// 寄存器的现值变，搬口成功之后由 RkgDispCluster0Move 再调一次，切片按这些行判。Mpo 为 0 时布局按 1 算一遍，行尾仍
// 注明叠加平面没启用。
_Use_decl_annotations_
VOID
RkgDispMpoPoolLogPorts (PRKG_DISP Disp)
{
  RKG_DISP_MPO_POOL Pool;
  uint32_t           LayoutMpo;
  ULONG              Port;
  ULONG              Mode;
  uint32_t           LayerSel;
  uint32_t           PortSel;

  if (Disp == NULL || Disp->GpuDisplay == 0) {
    return;
  }
  Mode = RkgDispCalcMpoMode(Disp->Plane.Mpo);
  LayoutMpo = (Mode != 0u) ? (uint32_t)Mode : 1u;
  LayerSel = RkgDispVop2OvlRead(Disp, RKG_DISP_VOP2_OVL_LAYER_SEL);
  PortSel = RkgDispVop2OvlRead(Disp, RKG_DISP_VOP2_OVL_PORT_SEL);
  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    if ((Disp->PortMask & RKG_DISP_PORT_BIT(Port)) == 0) {
      GpuLog('I', "disp.mpo: port %lu is not reported (PortMask 0x%lx): no pool", Port, Disp->PortMask);
      continue;
    }
    RkgDispMpoPoolCalc(Disp, Port, LayoutMpo, &Pool);
    if (Pool.State == RKG_DISP_MPO_POOL_OFF) {
      GpuLog('I', "disp.mpo: port %lu pool off (vp %lu, slots %lu..%lu, owner %lu, OVL_LAYER_SEL 0x%08lx, "
             "OVL_PORT_SEL 0x%08lx): %s%s", Port, (ULONG)Pool.Vp, (ULONG)Pool.FirstSlot, (ULONG)Pool.LastSlot,
             (ULONG)Pool.Owner, (ULONG)LayerSel, (ULONG)PortSel, RkgDispCalcMpoPoolName(Pool.Reason),
             (Mode == 0u) ? "; overlay planes are off (Mpo 0)" : "");
    } else {
      // 第二个叠加窗口按池的布局报：两个口都可能有（第一个口的两张布局给 CLUSTER2 或 ESMART2；CLUSTER0 归第二个口时
      // 它给 CLUSTER0 或 ESMART0），只有两个平面的池写 none。
      GpuLog('I', "disp.mpo: port %lu pool %s: %lu plane(s), desktop %s slot %lu mixer 0x%03lX, overlay %s slot %lu "
             "mixer 0x%03lX, overlay2 %s slot %lu mixer 0x%03lX (vp %lu, slots %lu..%lu, owner %lu): %s%s", Port,
             (Pool.State == RKG_DISP_MPO_POOL_OK) ? "ok" : "desktop only", (ULONG)Pool.Planes,
             RkgDispMpoWinName(Pool.Desktop.Win), (ULONG)Pool.Desktop.Slot, (ULONG)Pool.Desktop.MixerOff,
             (Pool.Planes >= 2u) ? RkgDispMpoWinName(Pool.Overlay.Win) : "none", (ULONG)Pool.Overlay.Slot,
             (ULONG)Pool.Overlay.MixerOff,
             (Pool.Planes >= 3u) ? RkgDispMpoWinName(Pool.Overlay2.Win) : "none", (ULONG)Pool.Overlay2.Slot,
             (ULONG)Pool.Overlay2.MixerOff,
             (ULONG)Pool.Vp, (ULONG)Pool.FirstSlot, (ULONG)Pool.LastSlot, (ULONG)Pool.Owner,
             RkgDispCalcMpoPoolName(Pool.Reason), (Mode == 0u) ? "; overlay planes are off (Mpo 0)" : "");
    }
  }
}

// ---- 探查档的自退出 ---------------------------------------------------------------------------------------------------
// 探查档只用来试，不该让开发板每次开机都超时恢复到蓝屏：本次加载发生过超时恢复，就把 Mpo 的值改回持久状态键里的 0
// 并刷盘（蓝屏前没刷盘的写入会丢）。参数键按系统规定只读，写回落在持久状态键；读 Mpo 时先读它（RkgDispReadParam），
// 下次加载读到 0。本次加载已经报给系统的能力不变：适配器能力只在初始化时问一次，改了也收不回。
// 超时恢复次数取 ResetFromTimeout 的 DDI 计数（每次加载从 0 起）。只在 PASSIVE 写注册表；别的 IRQL 直接返回，
// 留给下一个 PASSIVE 调用点。日志写一行原因并落盘，开发板蓝屏前也留得下来。
_Use_decl_annotations_
VOID
RkgDispMpoProbeExitCheck (PGPU_DEVICE Dev, PCSTR Where)
{
  PRKG_DISP      Disp;
  ULONG          Resets;
  NTSTATUS       St;
  NTSTATUS       OpenSt = STATUS_NOT_FOUND;
  NTSTATUS       SetSt = STATUS_NOT_FOUND;
  NTSTATUS       FlushSt = STATUS_NOT_FOUND;   // 没走到刷盘时日志里的取值

  if (Dev == NULL || (Disp = Dev->Disp) == NULL) {
    return;
  }
  Resets = (ULONG)InterlockedCompareExchange(&Dev->Diag.Ddi[RKG_DDI_RESETFROMTIMEOUT], 0, 0);
  if (RkgDispCalcMpoProbeExit((uint32_t)Disp->Plane.Mpo, (uint32_t)Resets,
                              (uint32_t)InterlockedCompareExchange(&Disp->Plane.MpoProbeExited, 0, 0)) == 0u) {
    return;
  }
  if (KeGetCurrentIrql() != PASSIVE_LEVEL) {
    return;
  }
  if (InterlockedCompareExchange(&Disp->Plane.MpoProbeExited, 1, 0) != 0) {
    return;                                       // 另一个调用点刚抢到
  }
  (VOID)GpuRegWriteStateULong(RKG_DISP_REG_MPO, 0, &OpenSt, &SetSt, &FlushSt);
  St = NT_SUCCESS(OpenSt) ? SetSt : OpenSt;
  GpuLog((NT_SUCCESS(St) && NT_SUCCESS(FlushSt)) ? 'W' : 'E',
         "disp.mpo: probe mode exit (%s): %lu timeout recovery(ies) in this load with Mpo 2; Mpo set to 0 in the "
         "persistent state (0x%08lx, open 0x%08lx), flushed (0x%08lx); this load keeps the reported overlay caps, the "
         "next boot starts with Mpo 0",
         Where, Resets, (ULONG)SetSt, (ULONG)OpenSt, (ULONG)FlushSt);
  GpuLogPersist();
}

// ---- 能力查询 -------------------------------------------------------------------------------------------------------
// 六项出参原样写；倍率按位型写进 float 字段（内核不做浮点运算，只搬 32 位值）。
static VOID
RkgDispMpoCapsOut (DXGKARG_GETMULTIPLANEOVERLAYCAPS *Out, const RKG_DISP_MPO_CAPS *Caps)
{
  Out->MaxPlanes = Caps->MaxPlanes;
  Out->MaxRGBPlanes = Caps->MaxRgbPlanes;
  Out->MaxYUVPlanes = Caps->MaxYuvPlanes;
  Out->OverlayCaps.Value = Caps->Caps;
  // 内核不做浮点运算：两个倍率按 32 位位型原样搬进 float 字段，不经过浮点类型（否则链接要 _fltused）。
  RtlCopyMemory(&Out->MaxStretchFactor, &Caps->MaxStretchBits, sizeof(Out->MaxStretchFactor));
  RtlCopyMemory(&Out->MaxShrinkFactor, &Caps->MaxShrinkBits, sizeof(Out->MaxShrinkFactor));
}

// 能力查询的日志：每源按 RkgDispCalcMpoLogDue 限频写返回的六个字段，返回值与该源上一次不同时也写。
// 最近一次取值记进 MpoCapsLast，0xE03 报它。端口写 "n/a" 是开关 0（不找端口），"none" 是求不到端口（另有一行原因），
// "unknown" 是端口只能按 Src[].TargetMask 作为最后的处理（当前拓扑里没有这个源，另写池按哪个口算）。
static VOID
RkgDispMpoCapsLog (PRKG_DISP Disp, ULONG Source, LONG Nth, ULONG Mode, ULONG Port, ULONG FromFeed,
                   const RKG_DISP_MPO_CAPS *Caps)
{
  RKG_DISP_MPO_CAPS Last;
  uint32_t          Changed;
  PCSTR             PortText;
  CHAR              PortTail[32];

  Last.MaxPlanes = (uint32_t)InterlockedExchange(&Disp->PlaneDiag.MpoCapsLast[Source][0], (LONG)Caps->MaxPlanes);
  Last.MaxRgbPlanes = (uint32_t)InterlockedExchange(&Disp->PlaneDiag.MpoCapsLast[Source][1], (LONG)Caps->MaxRgbPlanes);
  Last.MaxYuvPlanes = (uint32_t)InterlockedExchange(&Disp->PlaneDiag.MpoCapsLast[Source][2], (LONG)Caps->MaxYuvPlanes);
  Last.Caps = (uint32_t)InterlockedExchange(&Disp->PlaneDiag.MpoCapsLast[Source][3], (LONG)Caps->Caps);
  Last.MaxStretchBits = (uint32_t)InterlockedExchange(&Disp->PlaneDiag.MpoCapsLast[Source][4], (LONG)Caps->MaxStretchBits);
  Last.MaxShrinkBits = (uint32_t)InterlockedExchange(&Disp->PlaneDiag.MpoCapsLast[Source][5], (LONG)Caps->MaxShrinkBits);
  // 第一次没有"上一次"：MpoCapsLast 是清零分配的，比出来的"变了"不算数（第一次本来就写）
  Changed = (Nth > 1) ? RkgDispCalcMpoCapsDiffer(&Last, Caps) : 0u;
  if (RkgDispCalcMpoLogDue((uint32_t)Nth, Changed) == 0u) {
    return;
  }
  PortTail[0] = '\0';
  if (Mode == RKG_DISP_MPO_MODE_OFF) {
    PortText = "n/a";
  } else if (Port == RKG_DISP_MPO_PORT_NONE) {
    PortText = "none";
  } else if (FromFeed == 0u) {
    // 拓扑记录里没有这个源为哪个口提供画面：不报一个可能过时的端口号，只说明池是按哪个口算的
    PortText = "unknown";
    (VOID)RtlStringCbPrintfA(PortTail, sizeof(PortTail), ", pool by port %lu", Port);
  } else {
    PortText = (Port == 0u) ? "0" : "1";
  }
  GpuLog((Nth <= (LONG)RKG_DISP_MPO_LOG_FIRST || Changed != 0u) ? 'I' : 'D',
         "disp.mpo: caps source %lu call %ld (Mpo %lu, port %s%s)%s: MaxPlanes %lu, MaxRGBPlanes %lu, MaxYUVPlanes %lu, "
         "OverlayCaps 0x%08lx, MaxStretchFactor %lu/1000 (0x%08lx), MaxShrinkFactor %lu/1000 (0x%08lx)",
         Source, Nth, Disp->Plane.Mpo, PortText, PortTail, (Changed != 0u) ? ", changed" : "", (ULONG)Caps->MaxPlanes,
         (ULONG)Caps->MaxRgbPlanes, (ULONG)Caps->MaxYuvPlanes, (ULONG)Caps->Caps,
         (ULONG)RkgDispCalcMpoFactorMilli(Caps->MaxStretchBits), (ULONG)Caps->MaxStretchBits,
         (ULONG)RkgDispCalcMpoFactorMilli(Caps->MaxShrinkBits), (ULONG)Caps->MaxShrinkBits);
}

NTSTATUS APIENTRY
RkgDispGetMultiPlaneOverlayCaps (IN_CONST_HANDLE hAdapter, IN_OUT_PDXGKARG_GETMULTIPLANEOVERLAYCAPS pGetCaps)
{
  PGPU_DEVICE         Dev = (PGPU_DEVICE)hAdapter;
  PRKG_DISP           Disp;
  RKG_DISP_MPO_POOL   Pool;
  RKG_DISP_MPO_CAPS   Caps;
  RKG_DISP_MPO_LIMITS Limits;
  ULONG               Source;
  ULONG               Port;
  ULONG               FromFeed;
  ULONG               PoolPlanes;
  ULONG               DeskWin;
  ULONG               YuvPlanes;
  ULONG               Mode;
  LONG                Nth;

  Port = RKG_DISP_MPO_PORT_NONE;
  FromFeed = 0u;
  PoolPlanes = 0u;
  DeskWin = 0u;
  YuvPlanes = 0u;

  if (Dev == NULL || pGetCaps == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  Disp = Dev->Disp;
  if (Disp == NULL || Disp->GpuDisplay == 0) {
    return STATUS_NOT_IMPLEMENTED;
  }
  RkgDispMpoProbeExitCheck(Dev, "caps");          // dwm 重建设备时先问能力：超时恢复之后的第一个 PASSIVE 点之一
  Source = (ULONG)pGetCaps->VidPnSourceId;
  if (Source >= RkgDispSourceCount(Disp)) {
    ULONG SrcCount = RkgDispSourceCount(Disp);

    RtlZeroMemory(&Caps, sizeof(Caps));
    RkgDispMpoCapsOut(pGetCaps, &Caps);
    InterlockedIncrement(&Disp->PlaneDiag.MpoCapsBadSource);
    // 同一个原因只写第一次，之后只计数（这三个原因不占字段码的 32 格，见 RKG_DISP_MPO_REJ_SLOTS）
    Nth = InterlockedIncrement(&mMpoBadSourceSeen);
    if (Nth == 1) {
      GpuLog('W', "disp.mpo: GetMultiPlaneOverlayCaps source %lu is not 0..%lu: 0 planes", Source,
             (SrcCount != 0u) ? (ULONG)(SrcCount - 1u) : 0UL);
    }
    return STATUS_INVALID_PARAMETER;
  }
  // 每次合法源号的调用都计数，含下面返回 0 个平面的那种：系统问了几次、各回了什么，日志与 0xE03 都看得到
  Nth = InterlockedIncrement(&Disp->Plane.MpoCapsCalls[Source]);
  // 立体源期间叠加能力让出：MaxPlanes 返回 0，让 DWM 继续走桌面合成路径。第一次写出对象（源）、字段
  // （Src[].Stereo）与取值，之后只计数；离开立体后的第一次查询写恢复行。
  if (Disp->Src[Source].Stereo != 0) {
    RtlZeroMemory(&Caps, sizeof(Caps));
    RkgDispMpoCapsOut(pGetCaps, &Caps);
    Disp->PlaneDiag.MpoStereoYielded[Source] = 1;
    if (InterlockedIncrement(&Disp->PlaneDiag.MpoStereoRejects[Source]) == 1) {
      GpuLog('W', "disp.mpo: caps source %lu: Src[%lu].Stereo = 1, target mask 0x%lx: overlay planes are not supported "
             "while this stereo source is active; 0 planes returned (reason logged once, later ones counted)", Source,
             Source, (ULONG)Disp->Src[Source].TargetMask);
    }
    RkgDispMpoCapsLog(Disp, Source, Nth, RkgDispCalcMpoMode(Disp->Plane.Mpo), RKG_DISP_MPO_PORT_NONE, 0u, &Caps);
    return STATUS_SUCCESS;
  }
  if (Disp->PlaneDiag.MpoStereoYielded[Source] != 0) {
    Disp->PlaneDiag.MpoStereoYielded[Source] = 0;
    GpuLog('I', "disp.mpo: caps source %lu: Src[%lu].Stereo = 0 after stereo yield: overlay plane capabilities are "
           "restored", Source, Source);
  }
  // 开关 0：每源一个平面（只有桌面）。非 0：先按 Tgt[].Feed 把源换成端口，再按本口的池；源不在拓扑里时
  // 返回 0 个平面并写原因（源、Tgt[].Feed 与 TargetMask 的取值）。开关 0 也找一次端口：平面数为 1 时放大倍率
  // 按本口桌面窗口的类别报（RkgDispCalcMpoCaps），求不到口时按未知类别报 1.0；日志的端口仍按开关 0 写 n/a。
  RtlZeroMemory(&Caps, sizeof(Caps));
  Mode = RkgDispCalcMpoMode(Disp->Plane.Mpo);
  Port = RkgDispMpoSourcePort(Disp, Source, &FromFeed);
  if (Mode != 0u) {
    if (Port == RKG_DISP_MPO_PORT_NONE) {
      RkgDispMpoNoPort(Disp, Source, "caps");
      Port = RKG_DISP_MPO_PORT_NONE;
      FromFeed = 0u;
    } else {
      RkgDispMpoPoolCalc(Disp, Port, Mode, &Pool);
      PoolPlanes = Pool.Planes;
      DeskWin = Pool.Desktop.Win;
      // YUV 平面数 = 池里 Esmart 叠加窗口的个数：线性 YUV 只能进 Esmart（Y2R 与色度平面在它里面）
      YuvPlanes = RkgDispCalcMpoYuvPlanes(&Pool);
    }
  } else if (Port < RKG_DISP_PORT_COUNT) {
    DeskWin = Disp->Desk.DeskWin[Port];
  }
  if (Mode == 0u || Port != RKG_DISP_MPO_PORT_NONE) {
    RkgDispCalcMpoLimits(Mode, PoolPlanes, &Limits);
    (VOID)RkgDispCalcMpoCaps(Limits.CapsPlanes, DeskWin, YuvPlanes, &Caps);
  }
  RkgDispMpoCapsOut(pGetCaps, &Caps);
  RkgDispMpoCapsLog(Disp, Source, Nth, Mode, Port, FromFeed, &Caps);
  return STATUS_SUCCESS;
}

// ---- 第 3 版核对 ---------------------------------------------------------------------------------------------------
// 目标 2（DP）的核对第一次放行单平面时写一行（见 RkgDispMpoCheck3Body），只写第一次。
static volatile LONG mDpCheckSeen;
// 合成后能力查询。只在开关 PostComp 的有效值为 1 时安装（ddi.c 的显示 DDI 段），两个倍率取驱动加载时定下的
// 判定结果（RkgDispPostCompAtLoad）：放大 4.0 是 Cluster 窗口的放大上限，缩小 1.0 是因为核对拒绝一切缩小。
// 系统在两处调它：适配器初始化与设置时序时（仅当多平面的拉伸不可用），以及用户态调 D3DKMTGetPostCompositionCaps 时。
// 每次调用写一行：源号、本次加载的调用序号与报出的两个倍率。源号越界时报 1.0/1.0 并回参数无效，原因行只写第一次。
static LONG mPostCompCapsCalls;
static LONG mPostCompCapsBadSource;

NTSTATUS APIENTRY
RkgDispGetPostCompositionCaps (IN_CONST_HANDLE hAdapter, IN_OUT_PDXGKARG_GETPOSTCOMPOSITIONCAPS pGetCaps)
{
  PGPU_DEVICE                         Dev = (PGPU_DEVICE)hAdapter;
  const RKG_DISP_MPO_POSTCOMP_SWITCH *S = RkgDispPostCompAtLoad();
  uint32_t                            Stretch = RKG_DISP_MPO_SHRINK_1_BITS;
  uint32_t                            Shrink = RKG_DISP_MPO_SHRINK_1_BITS;
  ULONG                               Source;
  LONG                                Nth;

  if (Dev == NULL || pGetCaps == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  if (Dev->Disp == NULL || Dev->Disp->GpuDisplay == 0) {
    return STATUS_NOT_IMPLEMENTED;
  }
  Nth = InterlockedIncrement(&mPostCompCapsCalls);
  Source = (ULONG)pGetCaps->VidPnSourceId;
  if (Source >= RkgDispSourceCount(Dev->Disp)) {
    ULONG SrcCount = RkgDispSourceCount(Dev->Disp);

    RtlCopyMemory(&pGetCaps->MaxStretchFactor, &Stretch, sizeof(pGetCaps->MaxStretchFactor));
    RtlCopyMemory(&pGetCaps->MaxShrinkFactor, &Shrink, sizeof(pGetCaps->MaxShrinkFactor));
    if (InterlockedIncrement(&mPostCompCapsBadSource) == 1) {
      GpuLog('W', "disp.mpo: post composition caps call %ld: VidPnSourceId %lu is not 0..%lu: MaxStretchFactor "
             "%lu/1000, MaxShrinkFactor %lu/1000, STATUS_INVALID_PARAMETER", Nth, Source,
             (SrcCount != 0u) ? (ULONG)(SrcCount - 1u) : 0UL, (ULONG)RkgDispCalcMpoFactorMilli(Stretch),
             (ULONG)RkgDispCalcMpoFactorMilli(Shrink));
    }
    return STATUS_INVALID_PARAMETER;
  }
  Stretch = S->MaxStretchBits;
  Shrink = S->MaxShrinkBits;
  RtlCopyMemory(&pGetCaps->MaxStretchFactor, &Stretch, sizeof(pGetCaps->MaxStretchFactor));
  RtlCopyMemory(&pGetCaps->MaxShrinkFactor, &Shrink, sizeof(pGetCaps->MaxShrinkFactor));
  GpuLog('I', "disp.mpo: post composition caps source %lu call %ld (PostComp %lu, effective %lu): MaxStretchFactor "
         "%lu/1000 (0x%08lx), MaxShrinkFactor %lu/1000 (0x%08lx)", Source, Nth, (ULONG)S->Raw, (ULONG)S->Effective,
         (ULONG)RkgDispCalcMpoFactorMilli(Stretch), (ULONG)Stretch, (ULONG)RkgDispCalcMpoFactorMilli(Shrink),
         (ULONG)Shrink);
  return STATUS_SUCCESS;
}

// 整次调用因一个源被拒时，同一次调用里其它源各写一行归属：那些源的平面没有被单独判过，它们的拒绝是整次结论带出来的。
// 不写这一行，`mpo check` 里另一个源的 reject 计数就没有对应的原因，日志看上去像"拒绝没有原因"。
// 去重按源（槽 RKG_DISP_MPO_REJ_OTHER）：同一个源的这种行只写第一次，行里有失败源的源号、平面、字段与取值。
static VOID
RkgDispMpoRejectOthersEx (const DXGKARG_CHECKMULTIPLANEOVERLAYSUPPORT3 *pCheck, PRKG_DISP Disp, ULONG Source,
                          ULONG Plane, ULONG Layer, ULONG Win, ULONG Field, uint32_t Value, PCSTR FieldName)
{
  const DXGK_MULTIPLANE_OVERLAY_PLANE_WITH_SOURCE2 *P;
  uint32_t                                         Mask;
  uint32_t                                         Others;
  ULONG                                            i;
  ULONG                                            s;

  Mask = 0u;
  for (i = 0; pCheck->ppPlanes != NULL && i < pCheck->PlaneCount; i++) {
    P = pCheck->ppPlanes[i];
    if (P != NULL) {
      Mask |= RkgDispCalcMpoSourceBit((uint32_t)P->VidPnSourceId);
    }
  }
  Others = RkgDispCalcMpoOtherSources(Mask, (uint32_t)Source);
  for (s = 0; s < RKG_DISP_SRC_COUNT; s++) {
    if ((Others & (1u << s)) == 0u) {
      continue;
    }
    if (InterlockedIncrement(&mMpoOtherRejects[s]) != 1) {
      continue;
    }
    GpuLog('W', "disp.mpo: check source %lu rejected (Mpo %lu): the call was rejected for source %lu "
           "(plane %lu layer %lu window %s, field %s, value %ld (0x%08lx)); no plane of this source was judged",
           s, Disp->Plane.Mpo, Source, Plane, Layer, RkgDispMpoWinName(Win),
           (FieldName != NULL) ? FieldName : RkgDispCalcMpoFieldName(Field), (LONG)Value,
           (ULONG)Value);
  }
}

// 归属行仍按字段码取名；clone 用 Ex 传入专用字段文本，避免与普通池容量拒绝共用去重槽。
static VOID
RkgDispMpoRejectOthers (const DXGKARG_CHECKMULTIPLANEOVERLAYSUPPORT3 *pCheck, PRKG_DISP Disp, ULONG Source,
                        ULONG Plane, ULONG Layer, ULONG Win, ULONG Field, uint32_t Value)
{
  RkgDispMpoRejectOthersEx(pCheck, Disp, Source, Plane, Layer, Win, Field, Value, NULL);
}

// 复制拒绝有独立的按（源，有效目标掩码）计数，不占普通字段码的 32 个去重槽：既往池拒绝不覆盖首次复制拒绝日志，
// 从双 HDMI 复制切换到含目标 2 的复制时也会为新的目标组合写出一次原因，此后仅计数。
static LONG mMpoCloneRejects[RKG_DISP_SRC_COUNT][1u << RKG_DISP_TGT_COUNT];

static VOID
RkgDispMpoCloneLogReject (const DXGKARG_CHECKMULTIPLANEOVERLAYSUPPORT3 *pCheck, PRKG_DISP Disp, ULONG Source,
                          ULONG Plane, ULONG Layer, uint32_t TargetMask)
{
  LONG Nth = InterlockedIncrement(&mMpoCloneRejects[Source][TargetMask & RKG_DISP_TGT_MASK_ALL]);

  if (Nth == 1) {
    GpuLog('W', "disp.mpo: check source %lu rejected (Mpo %lu): plane %lu layer %lu window none, "
           "field clone targets (bit mask), value %ld (0x%08lx); clone: %s share this source; "
           "an overlay cannot be enabled on only one output", Source, Disp->Plane.Mpo, Plane, Layer, (LONG)TargetMask,
           (ULONG)TargetMask, RkgDispCalcMpoCloneTargetsName(TargetMask));
  }
  RkgDispMpoRejectOthersEx(pCheck, Disp, Source, Plane, Layer, 0, RKG_DISP_MPO_F_POOL, TargetMask,
                           "clone targets (bit mask)");
}

// 拒绝日志：按（源，字段码）去重，第一次写对象（源、平面序号、层号、窗口）、字段与取值，之后只计数。
// Why 非空时接在行尾，用于纯函数字段码表达不了的原因（例如分配记录读不到、源号不一致）。
// Others 为 TRUE 时同一次调用里其它源另写归属行（RkgDispMpoRejectOthers），与本行各自去重。
// 归属行只在按源分组之后写：分组之前的拒绝里，平面表可能读不到、源号可能越界，按源算归属会写错源。
// 返回 TRUE = 这一次写了日志（第一次），FALSE = 这个原因已经写过、只加了计数。
static BOOLEAN
RkgDispMpoLogRejectEx (const DXGKARG_CHECKMULTIPLANEOVERLAYSUPPORT3 *pCheck, PRKG_DISP Disp, ULONG Source, ULONG Plane,
                       ULONG Layer, ULONG Win, ULONG Field, uint32_t Value, PCSTR Why, BOOLEAN Others,
                       const RKG_DISP_MPO_CHECK3 *Info)
{
  ULONG    Slot;
  ULONG    RawSource;
  LONG     Nth;
  BOOLEAN  Wrote;
  CHAR     Details[192];
  CHAR     FmtTail[24];
  RKG_DISP_MPO_YUV_FMT Fmt;

  if (Disp == NULL) {
    return FALSE;
  }
  RawSource = Source;
  if (Source >= RKG_DISP_SRC_COUNT) {
    Source = 0;   // 源号越界没有自己的计数格；原因写在 Why 里
  }
  Slot = (Field < RKG_DISP_MPO_REJ_SLOTS) ? Field : (RKG_DISP_MPO_REJ_SLOTS - 1u);
  Nth = InterlockedIncrement(&Disp->Plane.MpoRejectCount[Source][Slot]);
  Wrote = (Nth == 1) ? TRUE : FALSE;
  // 格式一条的取值是分配格式的原值：YUV 与 P010 在数字后面写格式名，日志里不用回头查格式表
  FmtTail[0] = '\0';
  if (Field == RKG_DISP_MPO_F_FORMAT) {
    if (RkgDispCalcMpoYuvFormat(Value, &Fmt) != 0u && Fmt.Name != NULL) {
      (VOID)RtlStringCbPrintfA(FmtTail, sizeof(FmtTail), " (%s)", Fmt.Name);
    } else if (Value == RKG_DISP_MPO_FMT_P010) {
      (VOID)RtlStringCbPrintfA(FmtTail, sizeof(FmtTail), " (P010)");
    }
  }
  Details[0] = '\0';
  if (Info != NULL && Info->HasAttr != 0u) {
    (VOID)RtlStringCbPrintfA(Details, sizeof(Details), "; src %ld,%ld,%ld,%ld dst %ld,%ld,%ld,%ld alloc %lux%lu layout %lu",
                             (LONG)Info->Attr.SrcLeft, (LONG)Info->Attr.SrcTop, (LONG)Info->Attr.SrcRight,
                             (LONG)Info->Attr.SrcBottom, (LONG)Info->Attr.DstLeft, (LONG)Info->Attr.DstTop,
                             (LONG)Info->Attr.DstRight, (LONG)Info->Attr.DstBottom, (ULONG)Info->Attr.AllocWidth,
                             (ULONG)Info->Attr.AllocHeight, (ULONG)Info->Attr.Layout);
  }
  if (Wrote != FALSE) {
    GpuLog('W', "disp.mpo: check source %lu rejected (Mpo %lu): plane %lu layer %lu window %s, field %s, "
           "value %ld (0x%08lx)%s%s%s%s", Source, Disp->Plane.Mpo, Plane, Layer, RkgDispMpoWinName(Win),
           RkgDispCalcMpoFieldName(Field), (LONG)Value, (ULONG)Value, FmtTail, (Why != NULL) ? "; " : "",
           (Why != NULL) ? Why : "", Details);
  }
  // 归属行不跟着本行的去重走：本行写过没写过，别的源的计数都要有一句解释
  if (Others != FALSE) {
    RkgDispMpoRejectOthers(pCheck, Disp, RawSource, Plane, Layer, Win, Field, Value);
  }
  return Wrote;
}

// 没有完整平面结果的入口沿用原拒绝行；逐平面核对在下面把 Info 交给扩展入口补写几何。
static BOOLEAN
RkgDispMpoLogReject (const DXGKARG_CHECKMULTIPLANEOVERLAYSUPPORT3 *pCheck, PRKG_DISP Disp, ULONG Source, ULONG Plane,
                     ULONG Layer, ULONG Win, ULONG Field, uint32_t Value, PCSTR Why, BOOLEAN Others)
{
  return RkgDispMpoLogRejectEx(pCheck, Disp, Source, Plane, Layer, Win, Field, Value, Why, Others, NULL);
}

// 探测档：前 8 次请求逐平面写一行（层号、开关、格式、源与目标矩形、旋转、翻转、混合、颜色空间、拉伸质量、
// SDR 白点），之后只靠 MpoCheckCalls 计数。一次请求超过 8 个平面时只写一行合计，避免日志被重复行占满。
// 一次调用可以跨源，每行写它自己那个平面的 VidPnSourceId（不再写第 0 个平面的源）；
// 计数按源分开，同一个源在一次调用里只加一次，前 8 次的判据按该源自己的次数。
// 计数挪到 DDI 外层（三档都计），这里只用外层给的本次序号 Nth（不涉及的源是 0）。
static VOID
RkgDispMpoProbeLog (PGPU_DEVICE Dev, const DXGKARG_CHECKMULTIPLANEOVERLAYSUPPORT3 *pCheck, const LONG *Nth)
{
  const DXGK_MULTIPLANE_OVERLAY_PLANE_WITH_SOURCE2 *P;
  RKG_DISP_FLIP_ALLOC                              Alloc;
  RKG_DISP_MPO_YUV_FMT                             YuvFmt;
  PCSTR                                            YuvName;
  CHAR                                             YuvFmtTail[24];
  ULONG                                            i;
  ULONG                                            Count;
  ULONG                                            Source;
  ULONG                                            Format;

  Count = pCheck->PlaneCount;
  if (Count > RKG_DISP_MPO_PROBE_PLANES) {
    Count = RKG_DISP_MPO_PROBE_PLANES;
  }
  for (i = 0; i < Count; i++) {
    P = pCheck->ppPlanes[i];
    if (P == NULL) {
      GpuLog('I', "disp.mpo: probe plane %lu: null", i);
      continue;
    }
    Source = (ULONG)P->VidPnSourceId;
    if (Source >= RKG_DISP_SRC_COUNT) {
      GpuLog('I', "disp.mpo: probe plane %lu: source %lu out of range", i, Source);
      continue;
    }
    if (Nth[Source] > (LONG)RKG_DISP_MPO_LOG_FIRST) {
      continue;
    }
    Format = 0xFFFFFFFFu;
    YuvName = "";
    if (NT_SUCCESS(RkgAllocQueryFlip(P->hAllocation, Dev, &Alloc))) {
      Format = Alloc.Format;
      if (RkgDispCalcMpoYuvFormat(Format, &YuvFmt) != 0u && YuvFmt.Name != NULL) {
        (void)RtlStringCbPrintfA(YuvFmtTail, sizeof(YuvFmtTail), " (%s)", YuvFmt.Name);
        YuvName = YuvFmtTail;
      }
    }
    GpuLog('I', "disp.mpo: probe source %lu request %ld plane %lu: layer %lu listed format 0x%lx%s "
           "src %ld,%ld,%ld,%ld dst %ld,%ld,%ld,%ld rot %lu flip 0x%lx blend %lu cs %lu stretch %lu sdr %lu",
           Source, Nth[Source], i, (ULONG)P->LayerIndex,
           (ULONG)Format, YuvName, (LONG)P->PlaneAttributes.SrcRect.left, (LONG)P->PlaneAttributes.SrcRect.top,
           (LONG)P->PlaneAttributes.SrcRect.right, (LONG)P->PlaneAttributes.SrcRect.bottom,
           (LONG)P->PlaneAttributes.DstRect.left, (LONG)P->PlaneAttributes.DstRect.top,
           (LONG)P->PlaneAttributes.DstRect.right, (LONG)P->PlaneAttributes.DstRect.bottom,
           (ULONG)P->PlaneAttributes.Rotation, (ULONG)P->PlaneAttributes.Flags.Value,
           (ULONG)P->PlaneAttributes.Blend.Value, (ULONG)P->PlaneAttributes.ColorSpaceType,
           (ULONG)P->PlaneAttributes.StretchQuality, (ULONG)P->PlaneAttributes.SDRWhiteLevel);
  }
  if (pCheck->PlaneCount > RKG_DISP_MPO_PROBE_PLANES) {
    GpuLog('I', "disp.mpo: probe: %lu more plane(s) not logged",
           (ULONG)pCheck->PlaneCount - RKG_DISP_MPO_PROBE_PLANES);
  }
}

// 核对放行之后，日志要写每个叠加层分到哪个窗口：按与核对同一个分派函数算一遍。核对请求只列要开的平面，所以
// 平面表里只填分派要用的四项（层号、开着、格式、布局）。池没算过（开关 0）或算不出来时 Win 与 DeskWin 都是 0：
// 放行的结论已经出来，这一遍只给日志添一项，算不出来就写 none。
static VOID
RkgDispMpoPassAssign (PGPU_DEVICE Dev, PRKG_DISP Disp, const DXGKARG_CHECKMULTIPLANEOVERLAYSUPPORT3 *pCheck,
                      ULONG Source, RKG_DISP_MPO_ASSIGN *Out, uint32_t *DeskWin)
{
  const DXGK_MULTIPLANE_OVERLAY_PLANE_WITH_SOURCE2 *P;
  RKG_DISP_MPO_PLANE_IN                            Pl[RKG_DISP_MPO_MAX_PLANES];
  RKG_DISP_MPO_POOL                                Pool;
  RKG_DISP_FLIP_ALLOC                              Alloc;
  uint32_t                                         Mode;
  ULONG                                            Port;
  ULONG                                            Count;
  ULONG                                            i;

  RtlZeroMemory(Out, sizeof(*Out));
  if (DeskWin != NULL) {
    *DeskWin = 0u;
  }
  Port = RkgDispMpoSourcePort(Disp, Source, NULL);
  if (Port == RKG_DISP_MPO_PORT_NONE) {
    if (Source >= RKG_DISP_PORT_COUNT) {
      return;
    }
    Port = Source;                        // 与本体同一处理：开关 0 时按源号当端口
  }
  Mode = RkgDispCalcMpoMode(Disp->Plane.Mpo);
  (VOID)RkgDispMpoPoolCalc(Disp, Port, (Mode != 0u) ? Mode : 1u, &Pool);
  if (DeskWin != NULL) {
    *DeskWin = Pool.Desktop.Win;
  }
  RtlZeroMemory(Pl, sizeof(Pl));
  Count = 0u;
  for (i = 0; i < pCheck->PlaneCount && Count < RKG_DISP_MPO_MAX_PLANES; i++) {
    P = pCheck->ppPlanes[i];
    if (P == NULL || (ULONG)P->VidPnSourceId != Source) {
      continue;
    }
    Pl[Count].LayerIndex = (uint32_t)P->LayerIndex;
    Pl[Count].Enabled = 1u;
    if (NT_SUCCESS(RkgAllocQueryFlip(P->hAllocation, Dev, &Alloc))) {
      Pl[Count].Format = Alloc.Format;
      Pl[Count].Layout = Alloc.Layout;
    }
    Count++;
  }
  if (Count == 0u) {
    return;
  }
  if (RkgDispCalcMpoAssignPlanes(&Pool, Pl, Count, Out) != RKG_DISP_MPO_AS_OK) {
    RtlZeroMemory(Out, sizeof(*Out));
  }
}

// 逐平面取证行：本源的核对被判为拒绝时，按这一次调用里这个源的每个平面写一行。行里的窗口取分派结果
// （RkgDispCalcMpoLayerWindow），格式、布局、分配宽高、建立进程号与资源种类取分配记录（RkgAllocQueryFlip），
// 资源种类按翻页的同一套分类写（dwm 主表面、可显示分配、其它）。读不到分配记录时仍写句柄，后四项写 unknown
// 并带上状态码。
// 只读：取分配记录与分派结果都用现成的只读函数，不改变核对的结论。限频见上面的 mMpoEvidenceBlocks。
static VOID
RkgDispMpoEvidenceLog (PGPU_DEVICE Dev, PRKG_DISP Disp, const DXGKARG_CHECKMULTIPLANEOVERLAYSUPPORT3 *pCheck,
                       ULONG Source, PCSTR Outcome)
{
  const DXGK_MULTIPLANE_OVERLAY_PLANE_WITH_SOURCE2 *P;
  RKG_DISP_MPO_ASSIGN                              Asg;
  RKG_DISP_FLIP_ALLOC                              Alloc;
  RKG_DISP_MPO_YUV_FMT                             YuvFmt;
  PCSTR                                            YuvName;
  CHAR                                             YuvFmtTail[16];
  NTSTATUS                                         St;
  uint32_t                                         DeskWin;
  uint32_t                                         Win;
  PCSTR                                            WinName;
  uint32_t                                         Class;
  ULONG                                            Layer;
  ULONG                                            i;

  if (Disp == NULL || pCheck == NULL || pCheck->ppPlanes == NULL || Source >= RKG_DISP_SRC_COUNT) {
    return;
  }
  if (RkgDispCalcMpoLogDue((uint32_t)InterlockedIncrement(&mMpoEvidenceBlocks[Source]), 0u) == 0u) {
    return;
  }
  RkgDispMpoPassAssign(Dev, Disp, pCheck, Source, &Asg, &DeskWin);
  for (i = 0; i < pCheck->PlaneCount; i++) {
    P = pCheck->ppPlanes[i];
    if (P == NULL || (ULONG)P->VidPnSourceId != Source) {
      continue;
    }
    Layer = (ULONG)P->LayerIndex;
    Win = RkgDispCalcMpoLayerWindow((uint32_t)Layer, DeskWin, &Asg);
    WinName = RkgDispMpoLayerWinName(Layer, Win, &Asg);
    St = RkgAllocQueryFlip(P->hAllocation, Dev, &Alloc);
    if (!NT_SUCCESS(St)) {
      GpuLog('I', "disp.mpo: check source %lu %s plane %lu: layer %lu window %s, format unknown, layout unknown, "
             "allocation %p, pid unknown, kind unknown (allocation record not readable, 0x%08lx)",
             Source, Outcome, i, Layer, WinName, P->hAllocation, (ULONG)St);
      continue;
    }
    YuvName = "";
    if (RkgDispCalcMpoYuvFormat(Alloc.Format, &YuvFmt) != 0u && YuvFmt.Name != NULL) {
      (VOID)RtlStringCbPrintfA(YuvFmtTail, sizeof(YuvFmtTail), " (%s)", YuvFmt.Name);
      YuvName = YuvFmtTail;
    }
    Class = RkgDispCalcFlipClass(Alloc.StdType, Alloc.PrivFlags, Alloc.Surf);
    GpuLog('I', "disp.mpo: check source %lu %s plane %lu: layer %lu window %s, format %lu%s layout %lu, "
           "allocation %p %lux%lu, pid %lu, kind %s",
           Source, Outcome, i, Layer, WinName, (ULONG)Alloc.Format, YuvName, (ULONG)Alloc.Layout,
           P->hAllocation, (ULONG)Alloc.Width, (ULONG)Alloc.Height, (ULONG)Alloc.OwnerPid,
           RkgDispCalcFlipClassName(Class));
  }
}

// 核对放行时的属性行：本源的每个平面写一行，带这次调用的平面数、合成后参数的个数与指针是否为空，平面的层号、
// 格式、布局、分到的窗口、分配句柄、建立分配的进程号与资源种类，以及源与目标矩形、旋转、拉伸质量、颜色空间、
// SDR 白点、混合与翻转。核对的入参里没有格式与布局，按分配句柄读本驱动的记录；读不到写 0xffffffff，资源种类写
// other（放行的调用不会这样：读不到记录的平面已被拒）。格式是 NV12、YUY2 时在数字后面写格式名，日志里不用回头查
// 格式表。资源种类与拒绝的取证行（RkgDispMpoEvidenceLog）同一套叫法，一次上板就能分清哪个平面属于谁。
// 每次放行都调本函数：先按本源各平面的层号、窗口、格式与颜色空间算配置键（RkgDispCalcMpoPassKey）并与上一次放行
// 的键比，再按 RkgDispCalcMpoLogDue 决定写不写。CountChanged 是调用方按平面数比出的"平面数变了"；平面数不变而配置
// 键变了时行里写 ", plane config changed"。两种变化都在限频之外写、级别是 I，所以每种新的叠加配置（例如 ESMART0 上
// 的 NV12、颜色空间 8）第一次放行必有一行（开发板实测：前一个应用的 RGB 叠加也是两个平面，只比平面数时
// 这一次落在第 9～255 次之间，一行都没写）。只读、只写日志，不改核对的结论。
static VOID
RkgDispMpoPassLog (PGPU_DEVICE Dev, PRKG_DISP Disp, const DXGKARG_CHECKMULTIPLANEOVERLAYSUPPORT3 *pCheck,
                   ULONG Source, LONG Pass, LONG Call, uint32_t CountChanged)
{
  const DXGK_MULTIPLANE_OVERLAY_PLANE_WITH_SOURCE2 *P;
  RKG_DISP_MPO_ASSIGN                              Asg;
  RKG_DISP_FLIP_ALLOC                              Alloc;
  RKG_DISP_MPO_YUV_FMT                             YuvFmt;
  RKG_DISP_MPO_PASS_PLANE                          KeyPl[RKG_DISP_MPO_MAX_PLANES];
  PCSTR                                            YuvName;
  CHAR                                             YuvFmtTail[24];
  uint32_t                                         DeskWin;
  uint32_t                                         Win;
  PCSTR                                            WinName;
  uint32_t                                         Class;
  uint32_t                                         Key;
  uint32_t                                         KeyCount;
  uint32_t                                         ConfigChanged;
  ULONG                                            i;
  ULONG                                            Format;
  ULONG                                            Layout;
  ULONG                                            Pid;
  ULONG                                            Layer;

  if (Source >= RKG_DISP_SRC_COUNT) {
    return;
  }
  RkgDispMpoPassAssign(Dev, Disp, pCheck, Source, &Asg, &DeskWin);
  // 配置键：本源的平面按平面表的先后取前 RKG_DISP_MPO_MAX_PLANES 个（放行的调用每口不超过这个数，超出的由平面数的
  // 比较兜住）。窗口按与写出时同一个分派结果取，叠加层没分到窗口时记 RKG_DISP_MPO_PASS_NO_WIN（与行里的 none 对应）。
  KeyCount = 0u;
  for (i = 0; i < pCheck->PlaneCount && KeyCount < RKG_DISP_MPO_MAX_PLANES; i++) {
    P = pCheck->ppPlanes[i];
    if (P == NULL || (ULONG)P->VidPnSourceId != Source) {
      continue;
    }
    Layer = (ULONG)P->LayerIndex;
    KeyPl[KeyCount].Layer = (uint32_t)Layer;
    KeyPl[KeyCount].Window = (Layer == 0u || (Layer <= RKG_DISP_MPO_AS_LAYERS && (Asg.WinOn & (1u << (Layer - 1u))) != 0u))
                                 ? RkgDispCalcMpoLayerWindow((uint32_t)Layer, DeskWin, &Asg)
                                 : RKG_DISP_MPO_PASS_NO_WIN;
    KeyPl[KeyCount].Format = NT_SUCCESS(RkgAllocQueryFlip(P->hAllocation, Dev, &Alloc)) ? (uint32_t)Alloc.Format
                                                                                          : 0xFFFFFFFFu;
    KeyPl[KeyCount].ColorSpace = (uint32_t)P->PlaneAttributes.ColorSpaceType;
    KeyCount++;
  }
  Key = RkgDispCalcMpoPassKey(KeyPl, KeyCount);
  ConfigChanged = ((uint32_t)InterlockedExchange(&mMpoPassKey[Source], (LONG)Key) != Key && Pass > 1) ? 1u : 0u;
  if (RkgDispCalcMpoLogDue((uint32_t)Pass, CountChanged | ConfigChanged) == 0u) {
    return;
  }
  for (i = 0; i < pCheck->PlaneCount; i++) {
    P = pCheck->ppPlanes[i];
    if (P == NULL || (ULONG)P->VidPnSourceId != Source) {
      continue;
    }
    Format = 0xFFFFFFFFu;
    Layout = 0xFFFFFFFFu;
    // 读不到记录时资源种类按"其它"写：分类函数对空的三项就回这一类（与翻页的分类同一个函数，不另写一份取值）
    Class = RkgDispCalcFlipClass(0u, 0u, 0u);
    Pid = 0u;
    if (NT_SUCCESS(RkgAllocQueryFlip(P->hAllocation, Dev, &Alloc))) {
      Format = Alloc.Format;
      Layout = Alloc.Layout;
      Class = RkgDispCalcFlipClass(Alloc.StdType, Alloc.PrivFlags, Alloc.Surf);
      Pid = (ULONG)Alloc.OwnerPid;
    }
    YuvName = "";
    if (RkgDispCalcMpoYuvFormat(Format, &YuvFmt) != 0u && YuvFmt.Name != NULL) {
      (void)RtlStringCbPrintfA(YuvFmtTail, sizeof(YuvFmtTail), " (%s)", YuvFmt.Name);
      YuvName = YuvFmtTail;
    }
    Win = RkgDispCalcMpoLayerWindow((uint32_t)P->LayerIndex, DeskWin, &Asg);
    WinName = RkgDispMpoLayerWinName((ULONG)P->LayerIndex, Win, &Asg);
    GpuLog((Pass <= (LONG)RKG_DISP_MPO_LOG_FIRST || CountChanged != 0u || ConfigChanged != 0u) ? 'I' : 'D',
           "disp.mpo: check source %lu pass %ld (call %ld, Mpo %lu%s): %lu plane(s) in the call, post composition %lu "
           "(ppPostComposition %s); plane %lu layer %lu format %lu%s layout %lu window %s allocation %p "
           "pid %lu kind %s src %ld,%ld,%ld,%ld dst %ld,%ld,%ld,%ld "
           "rot %lu StretchQuality %lu ColorSpaceType %lu SDRWhiteLevel %lu Blend 0x%lx Flags 0x%lx",
           Source, Pass, Call, Disp->Plane.Mpo,
           (CountChanged != 0u) ? ", plane count changed" : ((ConfigChanged != 0u) ? ", plane config changed" : ""),
           (ULONG)pCheck->PlaneCount,
           (ULONG)pCheck->PostCompositionCount, (pCheck->ppPostComposition == NULL) ? "null" : "set", i,
           (ULONG)P->LayerIndex, Format, YuvName, Layout, WinName, P->hAllocation, Pid,
           RkgDispCalcFlipClassName(Class), (LONG)P->PlaneAttributes.SrcRect.left,
           (LONG)P->PlaneAttributes.SrcRect.top, (LONG)P->PlaneAttributes.SrcRect.right,
           (LONG)P->PlaneAttributes.SrcRect.bottom, (LONG)P->PlaneAttributes.DstRect.left,
           (LONG)P->PlaneAttributes.DstRect.top, (LONG)P->PlaneAttributes.DstRect.right,
           (LONG)P->PlaneAttributes.DstRect.bottom, (ULONG)P->PlaneAttributes.Rotation,
           (ULONG)P->PlaneAttributes.StretchQuality, (ULONG)P->PlaneAttributes.ColorSpaceType,
           (ULONG)P->PlaneAttributes.SDRWhiteLevel, (ULONG)P->PlaneAttributes.Blend.Value,
           (ULONG)P->PlaneAttributes.Flags.Value);
  }
}

// 系统给的一个平面（属性与分配记录）搬进纯结构。核对与第 3 版翻页都经它搬，两处的写表入参出自同一份数据
// （RkgDispCalcMpoPlaneWinIn 再按池与地址拼写表入参）。
static VOID
RkgDispMpoPlaneFromAttr (const DXGK_MULTIPLANE_OVERLAY_ATTRIBUTES3 *A, uint32_t Layer, uint32_t Window,
                         const RKG_DISP_FLIP_ALLOC *Alloc, RKG_DISP_MPO_PLANE_IN *Out)
{
  RtlZeroMemory(Out, sizeof(*Out));
  Out->LayerIndex = Layer;
  Out->Window = Window;
  Out->Enabled = 1u;
  Out->Format = Alloc->Format;
  Out->Layout = Alloc->Layout;
  Out->AllocWidth = Alloc->Width;
  Out->AllocHeight = Alloc->Height;
  Out->Pitch = Alloc->Pitch;
  Out->ChromaOffset = Alloc->ChromaOffset;
  Out->SegScannable = RkgDispCalcMpoAllocScannable(Alloc);
  Out->SegSet = Alloc->SegSet;
  Out->SrcLeft = (int32_t)A->SrcRect.left;
  Out->SrcTop = (int32_t)A->SrcRect.top;
  Out->SrcRight = (int32_t)A->SrcRect.right;
  Out->SrcBottom = (int32_t)A->SrcRect.bottom;
  Out->DstLeft = (int32_t)A->DstRect.left;
  Out->DstTop = (int32_t)A->DstRect.top;
  Out->DstRight = (int32_t)A->DstRect.right;
  Out->DstBottom = (int32_t)A->DstRect.bottom;
  Out->ClipLeft = (int32_t)A->ClipRect.left;
  Out->ClipTop = (int32_t)A->ClipRect.top;
  Out->ClipRight = (int32_t)A->ClipRect.right;
  Out->ClipBottom = (int32_t)A->ClipRect.bottom;
  Out->Rotation = (uint32_t)A->Rotation;
  Out->FlipFlags = (uint32_t)A->Flags.Value;
  Out->Blend = (uint32_t)A->Blend.Value;
  Out->ColorSpace = (uint32_t)A->ColorSpaceType;
  Out->StretchQuality = (uint32_t)A->StretchQuality;
  Out->SdrWhiteLevel = (uint32_t)A->SDRWhiteLevel;
}

static NTSTATUS RkgDispMpoCheck3Body(PGPU_DEVICE Dev, PRKG_DISP Disp, DXGKARG_CHECKMULTIPLANEOVERLAYSUPPORT3 *pCheck,
                                     const LONG *Nth);

// 第 3 版核对的入口：先按源记调用（三档都计），交给本体判，再按结论记放行或拒绝（RkgDispCalcMpoTally 定归属），
// 放行时按源限频写属性行。拒绝行由本体写，照旧按（源，字段码）去重。
NTSTATUS APIENTRY
RkgDispCheckMultiPlaneOverlaySupport3 (IN_CONST_HANDLE hAdapter,
                                       IN_OUT_PDXGKARG_CHECKMULTIPLANEOVERLAYSUPPORT3 pCheck)
{
  PGPU_DEVICE                                      Dev = (PGPU_DEVICE)hAdapter;
  PRKG_DISP                                        Disp;
  const DXGK_MULTIPLANE_OVERLAY_PLANE_WITH_SOURCE2 *P;
  RKG_DISP_MPO_TALLY                               Tally;
  LONG                                             Nth[RKG_DISP_SRC_COUNT];
  LONG                                             PerSrc[RKG_DISP_SRC_COUNT];
  LONG                                             Pass;
  uint32_t                                         Mask;
  uint32_t                                         Bit;
  uint32_t                                         Changed;
  NTSTATUS                                         St;
  ULONG                                            i;
  ULONG                                            s;

  if (Dev == NULL || pCheck == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  Disp = Dev->Disp;
  if (Disp == NULL || Disp->GpuDisplay == 0) {
    return STATUS_NOT_IMPLEMENTED;
  }
  RkgDispMpoProbeExitCheck(Dev, "check");
  // 涉及哪几个源、各几个平面：空平面与越界的源号不算（本体拒绝并写原因，计入 NoSource 或涉及的合法源）
  {
    ULONG SrcCount = RkgDispSourceCount(Disp);

    Mask = 0u;
    for (s = 0; s < RKG_DISP_SRC_COUNT; s++) {
      PerSrc[s] = 0;
      Nth[s] = 0;
    }
    for (i = 0; pCheck->ppPlanes != NULL && i < pCheck->PlaneCount; i++) {
      P = pCheck->ppPlanes[i];
      Bit = (P != NULL && (ULONG)P->VidPnSourceId < SrcCount) ? RkgDispCalcMpoSourceBit((uint32_t)P->VidPnSourceId) : 0u;
      if (P != NULL && (ULONG)P->VidPnSourceId == RKG_DISP_TGT_DP && RKG_DISP_TGT_DP < SrcCount) {
        Bit = RKG_DISP_TGT_BIT_DP;                   // 源 2 没有叠加平面的计数格，位图里仍要算上它
      }
      if (Bit != 0u) {
        Mask |= Bit;
        PerSrc[P->VidPnSourceId]++;
      }
    }
    for (s = 0; s < SrcCount; s++) {
      Nth[s] = ((Mask & (1u << s)) != 0u) ? InterlockedIncrement(&Disp->Plane.MpoCheckCalls[s]) : 0;
    }
  }
  St = RkgDispMpoCheck3Body(Dev, Disp, pCheck, Nth);
  RkgDispCalcMpoTally(Mask, (uint32_t)pCheck->PlaneCount, (pCheck->Supported != FALSE) ? 1u : 0u, &Tally);
  if (Tally.Empty != 0u) {
    InterlockedIncrement(&Disp->PlaneDiag.MpoCheckEmpty);
  }
  if (Tally.NoSource != 0u && (Mask & RKG_DISP_TGT_BIT_DP) == 0u) {
    InterlockedIncrement(&Disp->PlaneDiag.MpoCheckNoSource);
  }
  for (s = 0; s < RKG_DISP_MPO_SRC_COUNT && s < RkgDispSourceCount(Disp); s++) {
    if (Tally.Reject[s] != 0u) {
      InterlockedIncrement(&Disp->PlaneDiag.MpoCheckRejects[s]);
      // 被拒时按这一次调用里本源的每个平面写取证行：被拒的平面属于谁、同一次调用里还有谁的哪个平面
      RkgDispMpoEvidenceLog(Dev, Disp, pCheck, s, "rejected");
    }
    if (Tally.Pass[s] == 0u) {
      continue;
    }
    Pass = InterlockedIncrement(&Disp->PlaneDiag.MpoCheckPass[s]);
    // 本源的平面数与上一次放行时不同（例如桌面一个平面变成桌面加叠加）就多写一次，不等限频。平面数不变而窗口、
    // 格式或颜色空间变了的，由 RkgDispMpoPassLog 按配置键比出来，所以每次放行都调它、由它决定写不写。
    Changed = (InterlockedExchange(&Disp->PlaneDiag.MpoCheckLastPlanes[s], PerSrc[s]) != PerSrc[s] && Pass > 1) ? 1u : 0u;
    RkgDispMpoPassLog(Dev, Disp, pCheck, s, Pass, Nth[s], Changed);
  }
  return St;
}

// 第 3 版核对的合成后参数：逐项取出（RkgDispMpoPostCompTake）。恒等的一项（RkgDispCalcMpoPostCompIdentity）等于
// 没给，第一次写一行（本次加载只写一次），上板日志看得出系统给没给、给的是什么；不恒等的一项按源记下，交给同一个
// 源的组折算判定（RkgDispCalcMpoCheck3）。模式按本源已提交的模式取，还没提交过时不比尺寸。
static LONG mPostCompIdentitySeen;

// 核对的合成后参数原始行：系统给的每一项，按源在取值（四项与本源的模式）与上一次写出的不同时写一行，写出
// Flags、SrcRect、DstRect、Rotation 与判定结论。恒等与不恒等的都写：拒绝行按（源，字段码）去重，只有第一组取值，
// 桌面分辨率改变之后的取值要靠这一行看到。每源最多写 RKG_DISP_MPO_PC_RAW_LINES 行，写满时再写一行说明，
// 之后不写，防止两组取值交替出现时占满日志。
// 上一次的取值不加锁：两次核对同时进来时，最坏是多写或少写一行日志，不影响判定。
// 查看方法：在内核日志里搜 "raw post composition"。
#define RKG_DISP_MPO_PC_RAW_LINES  64

static RKG_DISP_MPO_POSTCOMP_IN mPostCompRawLast[RKG_DISP_SRC_COUNT];
static LONG                     mPostCompRawCount[RKG_DISP_SRC_COUNT];

static VOID
RkgDispMpoPostCompRaw (ULONG Source, ULONG Index, ULONG Count, const RKG_DISP_MPO_POSTCOMP_IN *In, uint32_t Identity)
{
  LONG Nth;

  if (mPostCompRawCount[Source] > RKG_DISP_MPO_PC_RAW_LINES) {
    return;
  }
  if (mPostCompRawCount[Source] != 0 && RtlEqualMemory(&mPostCompRawLast[Source], In, sizeof(*In))) {
    return;
  }
  mPostCompRawLast[Source] = *In;
  Nth = InterlockedIncrement(&mPostCompRawCount[Source]);
  if (Nth > RKG_DISP_MPO_PC_RAW_LINES) {
    GpuLog('I', "disp.mpo: check source %lu raw post composition: %ld line(s) written, further changes are not logged "
           "in this driver load", Source, (LONG)RKG_DISP_MPO_PC_RAW_LINES);
    return;
  }
  GpuLog('I', "disp.mpo: check source %lu raw post composition #%ld (entry %lu of %lu; %s): Flags 0x%lx SrcRect "
         "%ld,%ld,%ld,%ld DstRect %ld,%ld,%ld,%ld Rotation %lu, mode %lux%lu",
         Source, Nth, Index, Count,
         (Identity != 0u) ? "identity, accepted" : "not identity, judged by folding it into the planes of this source",
         (ULONG)In->Flags, (LONG)In->SrcLeft, (LONG)In->SrcTop, (LONG)In->SrcRight, (LONG)In->SrcBottom,
         (LONG)In->DstLeft, (LONG)In->DstTop, (LONG)In->DstRight, (LONG)In->DstBottom, (ULONG)In->Rotation,
         (ULONG)In->ModeWidth, (ULONG)In->ModeHeight);
}

// 表或项的指针为空、源号越界、同一个源给了两项不恒等的取值时整次拒绝：已把 pCheck 置成拒绝并写好日志、返回 FALSE。
// 否则返回 TRUE：Has[源] 为 1 的源，Post[源] 是它不恒等的一项（两个数组按 RKG_DISP_MPO_SRC_COUNT 项，调用方清零）。
static BOOLEAN
RkgDispMpoPostCompTake (DXGKARG_CHECKMULTIPLANEOVERLAYSUPPORT3 *pCheck, PRKG_DISP Disp, ULONG Source,
                        RKG_DISP_MPO_POSTCOMP_IN *Post, uint32_t *Has)
{
  const DXGK_MULTIPLANE_OVERLAY_POST_COMPOSITION_WITH_SOURCE *Pc;
  const DXGK_MULTIPLANE_OVERLAY_POST_COMPOSITION             *P;
  RKG_DISP_MPO_POSTCOMP_IN                                    In;
  ULONG                                                       SrcCount = RkgDispSourceCount(Disp);
  ULONG                                                       i;
  ULONG                                                       PcSource;
  uint32_t                                                    Identity;
  CHAR                                                        Why[200];

  if (pCheck->ppPostComposition == NULL) {
    RkgDispMpoLogReject(pCheck, Disp, Source, 0, 0, 0, RKG_DISP_MPO_F_POST_COMP, (uint32_t)pCheck->PostCompositionCount,
                        "post composition table pointer is null", FALSE);
    return FALSE;
  }
  for (i = 0; i < pCheck->PostCompositionCount; i++) {
    Pc = pCheck->ppPostComposition[i];
    if (Pc == NULL) {
      RkgDispMpoLogReject(pCheck, Disp, Source, 0, 0, 0, RKG_DISP_MPO_F_POST_COMP, (uint32_t)i,
                          "post composition entry pointer is null", FALSE);
      return FALSE;
    }
    PcSource = (ULONG)Pc->VidPnSourceId;
    if (PcSource >= SrcCount) {
      RkgDispMpoLogReject(pCheck, Disp, PcSource, 0, 0, 0, RKG_DISP_MPO_F_POST_COMP, (uint32_t)PcSource,
                          "post composition source out of range", FALSE);
      return FALSE;
    }
    P = &Pc->PostComposition;
    RtlZeroMemory(&In, sizeof(In));
    In.Flags = (uint32_t)P->Flags.Value;
    In.SrcLeft = (int32_t)P->SrcRect.left;
    In.SrcTop = (int32_t)P->SrcRect.top;
    In.SrcRight = (int32_t)P->SrcRect.right;
    In.SrcBottom = (int32_t)P->SrcRect.bottom;
    In.DstLeft = (int32_t)P->DstRect.left;
    In.DstTop = (int32_t)P->DstRect.top;
    In.DstRight = (int32_t)P->DstRect.right;
    In.DstBottom = (int32_t)P->DstRect.bottom;
    In.Rotation = (uint32_t)P->Rotation;
    In.ModeWidth = Disp->Src[PcSource].Mode.Width;
    In.ModeHeight = Disp->Src[PcSource].Mode.Height;
    if ((In.ModeWidth == 0u || In.ModeHeight == 0u) &&
        RkgDispCalcMpoDpOnlySource((uint32_t)PcSource, Disp->Src[PcSource].TargetMask) != 0u &&
        Disp->DpTgt.DpAppliedValid != 0) {
      In.ModeWidth = Disp->DpTgt.DpApplied.HDisplay;
      In.ModeHeight = Disp->DpTgt.DpApplied.VDisplay;
    }
    (VOID)RtlStringCbPrintfA(Why, sizeof(Why), "post composition %lu of %lu: source %lu flags 0x%lx src %ld,%ld,%ld,%ld "
                             "dst %ld,%ld,%ld,%ld rotation %lu, mode %lux%lu", i, (ULONG)pCheck->PostCompositionCount,
                             PcSource, (ULONG)In.Flags, (LONG)In.SrcLeft, (LONG)In.SrcTop, (LONG)In.SrcRight,
                             (LONG)In.SrcBottom, (LONG)In.DstLeft, (LONG)In.DstTop, (LONG)In.DstRight, (LONG)In.DstBottom,
                             (ULONG)In.Rotation, (ULONG)In.ModeWidth, (ULONG)In.ModeHeight);
    Identity = RkgDispCalcMpoPostCompIdentity(&In);
    RkgDispMpoPostCompRaw(PcSource, i, (ULONG)pCheck->PostCompositionCount, &In, Identity);
    if (Identity != 0u) {
      if (InterlockedCompareExchange(&mPostCompIdentitySeen, 1, 0) == 0) {
        GpuLog('I', "disp.mpo: check accepts an identity %s (no scaling, flip or rotation; nothing is written for it)",
               Why);
      }
      continue;
    }
    // 目标 2 的 CLUSTER0 仅按 1:1 写窗口，无论是源 2 还是驱动目标 2 的源 0、1 均无法执行非恒等合成后变换。
    if (PcSource >= RKG_DISP_MPO_SRC_COUNT ||
        RkgDispCalcMpoDpOnlySource((uint32_t)PcSource, Disp->Src[PcSource].TargetMask) != 0u ||
        (Disp->Src[PcSource].TargetMask & RKG_DISP_TGT_BIT_DP) != 0u) {
      RkgDispMpoLogReject(pCheck, Disp, PcSource, 0, 0, 0, RKG_DISP_MPO_F_POST_COMP, (uint32_t)PcSource,
                          (PcSource == RKG_DISP_TGT_DP)
                              ? "source 2 feeds target 2: target 2 has no overlay plane, its window is written 1:1"
                              : "target 2 (displayport) has no overlay plane, its window is written 1:1",
                          FALSE);
      return FALSE;
    }
    // 同一个源两项不恒等的取值：折算只能按一项做，说不清系统要哪一项，整次拒绝
    if (Has[PcSource] != 0u) {
      (VOID)RtlStringCbCatA(Why, sizeof(Why), "; a second non-identity entry for this source");
      RkgDispMpoLogReject(pCheck, Disp, PcSource, 0, 0, 0, RKG_DISP_MPO_F_POST_COMP, (uint32_t)i, Why, FALSE);
      return FALSE;
    }
    Post[PcSource] = In;
    Has[PcSource] = 1u;
  }
  return TRUE;
}

// 第 3 版核对的本体（取设备与计数在外层的入口里）。Nth 是外层记的本次各源序号。
static NTSTATUS
RkgDispMpoCheck3Body (PGPU_DEVICE Dev, PRKG_DISP Disp, DXGKARG_CHECKMULTIPLANEOVERLAYSUPPORT3 *pCheck, const LONG *Nth)
{
  const DXGK_MULTIPLANE_OVERLAY_PLANE_WITH_SOURCE2 *P;
  // 一次调用可以跨源，平面按源分组放。组内最多 RKG_DISP_MPO_MAX_PLANES 个，整次最多
  // MAX_PLANES × SRC_COUNT 个，所以局部数组按后者留，每组的平面在 Planes[] 里连续排。
  RKG_DISP_MPO_PLANE_IN                            Planes[RKG_DISP_MPO_MAX_PLANES * RKG_DISP_MPO_SRC_COUNT];
  uint32_t                                         Global[RKG_DISP_MPO_MAX_PLANES * RKG_DISP_MPO_SRC_COUNT];
  RKG_DISP_MPO_CHECK3_GROUP_IN                     Groups[RKG_DISP_MPO_SRC_COUNT];
  RKG_DISP_MPO_CHECK3_GROUPS_IN                    GroupsIn;
  RKG_DISP_MPO_POOL                                Pools[RKG_DISP_MPO_SRC_COUNT];
  RKG_DISP_WIN_GEOM                                DeskGeomBuf[RKG_DISP_MPO_SRC_COUNT];  // 每组的窗口几何记录
  RKG_DISP_MPO_POSTCOMP_IN                         PostIn[RKG_DISP_MPO_SRC_COUNT];   // 每源不恒等的合成后参数
  uint32_t                                         PostHas[RKG_DISP_MPO_SRC_COUNT];  // 1 = 该源有不恒等的一项
  RKG_DISP_MPO_CHECK3                              Out;
  RKG_DISP_MPO_LIMITS                              Limits;
  RKG_DISP_FLIP_ALLOC                              Alloc;
  NTSTATUS                                         AllocSt;
  RKG_DISP_MPO_PLANE_IN                            DpPlane;
  RKG_DISP_MPO_PLANE_IN                            *Pl;
  uint32_t                                         DpOnly[RKG_DISP_SRC_COUNT];       // 1 = 该源仅驱动目标 2（DP）
  uint32_t                                         SrcTotal[RKG_DISP_SRC_COUNT];     // 本次调用里该源的总平面数
  uint32_t                                         DpTotalPlanes;                    // 仅驱动目标 2 的各源平面总数
  uint32_t                                         PerSrc[RKG_DISP_MPO_SRC_COUNT];   // 每个 HDMI 组源的平面数
  uint32_t                                         HasOverlay[RKG_DISP_MPO_SRC_COUNT]; // 该源是否有非 0 层号平面
  uint32_t                                         Off[RKG_DISP_MPO_SRC_COUNT];      // 该源的平面块在 Planes[] 里的起点
  uint32_t                                         Fill[RKG_DISP_MPO_SRC_COUNT];     // 该源已经填了几个
  ULONG                                            Order[RKG_DISP_MPO_SRC_COUNT];    // 组序号 → 源号（按首次出现的次序）
  ULONG                                            Grp[RKG_DISP_MPO_SRC_COUNT];      // 源号 → 组序号
  ULONG                                            OverlayPlane[RKG_DISP_MPO_SRC_COUNT]; // 该源第一个非 0 层平面的整次序号
  ULONG                                            SecondPlane[RKG_DISP_MPO_SRC_COUNT];  // 该源第二个平面的整次序号
  ULONG                                            SrcCount;
  ULONG                                            GroupCount;
  ULONG                                            Source;
  ULONG                                            Port;
  ULONG                                            i;
  ULONG                                            g;
  ULONG                                            s;
  ULONG                                            Count;
  ULONG                                            Pos;
  ULONG                                            Mode;
  uint32_t                                         DpModeW;
  uint32_t                                         DpModeH;
  uint32_t                                         DpRej;
  uint32_t                                         R;
  CHAR                                             Why[64];
  CHAR                                             PostTail[256];
  PCSTR                                            Tail;
  const RKG_DISP_MPO_POSTCOMP_IN                  *Pc;

  pCheck->Supported = FALSE;
  pCheck->ReturnInfo.Value = 0;
  RtlZeroMemory(&Out, sizeof(Out));
  RtlZeroMemory(PostIn, sizeof(PostIn));
  RtlZeroMemory(PostHas, sizeof(PostHas));
  // 平面数为 0 是关平面翻页：不写任何窗口，继续扫上一帧，按支持处理
  if (pCheck->PlaneCount == 0u) {
    pCheck->Supported = TRUE;
    return STATUS_SUCCESS;
  }
  // 下面先核对平面表指针、各平面指针与源号范围：这几项不成立时无法按源计算归属，仅写主行（Others 传 FALSE）。
  if (pCheck->ppPlanes == NULL || pCheck->ppPlanes[0] == NULL) {
    RkgDispMpoLogReject(pCheck, Disp, 0, 0, 0, 0, RKG_DISP_MPO_F_PARAM, pCheck->PlaneCount,
                        "plane table pointer is null", FALSE);
    return STATUS_SUCCESS;
  }
  SrcCount = RkgDispSourceCount(Disp);
  Count = pCheck->PlaneCount;
  for (i = 0; i < Count; i++) {
    P = pCheck->ppPlanes[i];
    if (P == NULL) {
      RkgDispMpoLogReject(pCheck, Disp, 0, i, 0, 0, RKG_DISP_MPO_F_PARAM, i, "plane pointer is null", FALSE);
      return STATUS_SUCCESS;
    }
    if ((ULONG)P->VidPnSourceId >= SrcCount) {
      RkgDispMpoLogReject(pCheck, Disp, (ULONG)P->VidPnSourceId, i, (ULONG)P->LayerIndex, 0, RKG_DISP_MPO_F_SOURCE,
                          (ULONG)P->VidPnSourceId, "source out of range", FALSE);
      return STATUS_SUCCESS;
    }
  }
  Source = (ULONG)pCheck->ppPlanes[0]->VidPnSourceId;
  // 探测档：先逐平面写日志（前 8 次），判据都在后面依次做。日志要把系统的原始请求完整记下来，
  // "一组两个以上平面一律拒"也一样。
  Mode = RkgDispCalcMpoMode(Disp->Plane.Mpo);
  if (Mode == RKG_DISP_MPO_MODE_PROBE) {
    RkgDispMpoProbeLog(Dev, pCheck, Nth);
  }
  // 仅驱动目标 2（DP）的源（含源 2 及目标掩码为 0x4 的源 0、1）：VP0 仅分配槽 0 的 CLUSTER0 作桌面扫描，无叠加窗口。
  // 多于 1 个平面或层号非 0 时一律整次拒绝，不进入两个 HDMI 口的分组数组；单平面层 0 随后在下方按 CLUSTER0 的 1:1 规则核对。
  for (s = 0; s < RKG_DISP_SRC_COUNT; s++) {
    DpOnly[s] = (s < SrcCount) ? RkgDispCalcMpoDpOnlySource((uint32_t)s, Disp->Src[s].TargetMask) : 0u;
    SrcTotal[s] = 0u;
  }
  DpTotalPlanes = 0u;
  for (i = 0; i < Count; i++) {
    P = pCheck->ppPlanes[i];
    s = (ULONG)P->VidPnSourceId;
    SrcTotal[s]++;
    if (DpOnly[s] == 0u) {
      continue;
    }
    DpTotalPlanes++;
    DpRej = RkgDispCalcMpoDpTargetReject((uint32_t)s, Disp->Src[s].TargetMask, SrcTotal[s], (uint32_t)P->LayerIndex);
    if (DpRej != RKG_DISP_MPO_DP_OK) {
      pCheck->ReturnInfo.FailingPlane = i & 0xFu;
      RkgDispMpoLogReject(pCheck, Disp, s, i, (ULONG)P->LayerIndex, 0,
                          (DpRej == RKG_DISP_MPO_DP_REJ_COUNT) ? RKG_DISP_MPO_F_COUNT : RKG_DISP_MPO_F_LAYER,
                          (DpRej == RKG_DISP_MPO_DP_REJ_COUNT) ? SrcTotal[s] : (uint32_t)P->LayerIndex,
                          RkgDispCalcMpoDpTargetRejectWhy(DpRej), TRUE);
      return STATUS_SUCCESS;
    }
  }
  // 合成后参数与超过总上限的平面数不需要读分配记录：先按纯函数的字段码拒掉，日志写得出原因。
  // 探测档按组拒平面数同样不读分配记录，排在分组与组内上限之后、填平面之前（见下）。
  // 合成后参数逐项取出：恒等的（不缩放、不翻转、不旋转、整幅）等于没给；不恒等的按源记下，分组之后交给同一个源的组，
  // 由纯函数折算判定（RkgDispCalcMpoCheck3）。
  if (pCheck->PostCompositionCount != 0u && !RkgDispMpoPostCompTake(pCheck, Disp, Source, PostIn, PostHas)) {
    return STATUS_SUCCESS;
  }
  if ((Count - DpTotalPlanes) > RKG_DISP_MPO_MAX_PLANES * RKG_DISP_MPO_SRC_COUNT) {
    RkgDispMpoLogReject(pCheck, Disp, Source, 0, 0, 0, RKG_DISP_MPO_F_COUNT, (uint32_t)pCheck->PlaneCount,
                        "more planes than the per-port limit for both sources", FALSE);
    return STATUS_SUCCESS;
  }
  // 按源分组：组序取首次出现的次序，每组的平面在 Planes[] 里连续排，组内序号经 Global 翻成整次调用的序号。
  GroupCount = 0;
  for (g = 0; g < RKG_DISP_MPO_SRC_COUNT; g++) {
    PerSrc[g] = 0u;
    HasOverlay[g] = 0u;
    OverlayPlane[g] = 0u;
    SecondPlane[g] = 0u;
    Off[g] = 0u;
    Fill[g] = 0u;
    Grp[g] = 0u;
  }
  for (i = 0; i < Count; i++) {
    Source = (ULONG)pCheck->ppPlanes[i]->VidPnSourceId;
    if (DpOnly[Source] != 0u) {
      continue;                                    // 仅驱动目标 2 的源不进 HDMI 分组数组
    }
    if (PerSrc[Source] == 0u) {
      Grp[Source] = GroupCount;
      Order[GroupCount] = Source;
      GroupCount++;
    } else if (PerSrc[Source] == 1u) {
      SecondPlane[Source] = i;
    }
    if ((ULONG)pCheck->ppPlanes[i]->LayerIndex != 0u && HasOverlay[Source] == 0u) {
      HasOverlay[Source] = 1u;
      OverlayPlane[Source] = i;
    }
    PerSrc[Source]++;
  }
  // 组内平面数的上限是每口的上限；超过总上限的情形上面已经拒过
  for (g = 0; g < GroupCount; g++) {
    if (PerSrc[Order[g]] > RKG_DISP_MPO_MAX_PLANES) {
      RkgDispMpoLogReject(pCheck, Disp, Order[g], 0, 0, 0, RKG_DISP_MPO_F_COUNT, PerSrc[Order[g]],
                          "more planes than the per-port limit for this source", TRUE);
      return STATUS_SUCCESS;
    }
  }
  // 不恒等的合成后参数所属的源在这次调用里没有平面：没有平面可折算，判不了这一项，整次拒绝
  for (Source = 0; Source < RKG_DISP_MPO_SRC_COUNT; Source++) {
    if (PostHas[Source] != 0u && SrcTotal[Source] == 0u) {
      RkgDispMpoLogReject(pCheck, Disp, Source, 0, 0, 0, RKG_DISP_MPO_F_POST_COMP, (uint32_t)Source,
                          "a non-identity post composition for a source that has no plane in this call", TRUE);
      return STATUS_SUCCESS;
    }
  }
  // 探测档的上限按组判：一个源一组，一组的平面数超过核对放行的平面数就拒，原因写 "probe mode"。
  // 跨源的调用（一个平面一个源）在探测档照旧放行，不再是"整次两个以上平面就拒"。
  // 这一判不读分配记录，放在填平面之前：读不到记录时先报的是这里的 probe mode，不再排在 allocation record not readable 后面。
  RkgDispCalcMpoLimits(Mode, 0u, &Limits);
  if (Limits.ProbeReject != 0u) {
    for (g = 0; g < GroupCount; g++) {
      if (PerSrc[Order[g]] > Limits.CheckPlanes) {
        LONG Rej = InterlockedIncrement(&Disp->Plane.MpoProbeRejects[Order[g]]);

        pCheck->Supported = FALSE;
        pCheck->ReturnInfo.FailingPlane = 0;
        if (Rej == 1) {
          GpuLog('W', "disp.mpo: check source %lu rejected: plane count %lu, %s allows one plane per source (Mpo 2)",
                 Order[g], (ULONG)PerSrc[Order[g]], RKG_DISP_MPO_PROBE_REASON);
        }
        RkgDispMpoRejectOthers(pCheck, Disp, Order[g], 0, 0, 0, RKG_DISP_MPO_F_COUNT, PerSrc[Order[g]]);
        return STATUS_SUCCESS;
      }
    }
  }
  for (g = 0, Pos = 0; g < GroupCount; g++) {
    Off[Order[g]] = Pos;
    Pos += PerSrc[Order[g]];
  }
  // 逐组取端口、池与模式。源号不是端口号：按 Tgt[].Feed 找源所在的口；求不到时拒绝并写原因。
  // Mpo 0 例外：池不交给核对（只放行单平面），端口只用来填窗口与回退模式，按源号当端口保持改动前的行为。
  // 池按布局算（开关 0 也按 1 算，好把窗口填给日志）。开关 0 与探测档不把池交给核对：核对只放行单平面。
  for (g = 0; g < GroupCount; g++) {
    Source = Order[g];
    // 复制源（掩码 0x3、0x5、0x6、0x7）不能仅在一个输出上启用叠加层：HDMI 侧写清单与完成记录每源仅一份，目标 2 的
    // CLUSTER0 仅复制桌面层。仅单平面层 0 的调用不受限制；多于 1 个平面或含非 0 层号时整次拒绝，由 dwm 为各输出统一合成。
    if (RkgDispCalcMpoCloneReject(Disp->Src[Source].TargetMask,
                                  (PerSrc[Source] > 1u || HasOverlay[Source] != 0u) ? 1u : 0u) != 0u) {
      ULONG Bad = (HasOverlay[Source] != 0u) ? OverlayPlane[Source] : SecondPlane[Source];

      pCheck->ReturnInfo.FailingPlane = Bad & 0xFu;
      RkgDispMpoCloneLogReject(pCheck, Disp, Source, Bad, (ULONG)pCheck->ppPlanes[Bad]->LayerIndex,
                               Disp->Src[Source].TargetMask);
      return STATUS_SUCCESS;
    }
    Port = RkgDispMpoSourcePort(Disp, Source, NULL);
    if (Port == RKG_DISP_MPO_PORT_NONE) {
      if (Mode != RKG_DISP_MPO_MODE_OFF) {
        RkgDispMpoNoPort(Disp, Source, "check");
        // 整次调用因这个源被拒：同一次调用里别的源也记了拒绝，给它们各写一句归属
        RkgDispMpoRejectOthers(pCheck, Disp, Source, 0, 0, 0, RKG_DISP_MPO_F_SOURCE, (uint32_t)Source);
        return STATUS_SUCCESS;
      }
      Port = Source;
    }
    RkgDispMpoPoolCalc(Disp, Port, (Mode != 0u) ? (uint32_t)Mode : 1u, &Pools[g]);
    Groups[g].Source = (uint32_t)Source;
    Groups[g].ModeWidth = Disp->Src[Source].Mode.Width;
    Groups[g].ModeHeight = Disp->Src[Source].Mode.Height;
    // 平面颜色空间必须等于本源的输出色彩空间。记录没生效（没提交过 HDR、端口归固件或复制模式）时
    // 按 SDR 的 G22_P709（0）判，与改动前"只收 0"逐项相同。
    Groups[g].OutputColorSpace = (Disp->Tgt[Port].SetTimingValid != 0u)
                                     ? (uint32_t)Disp->Tgt[Port].SetTimingColorSpace
                                     : RKG_DISP_MPO_CS_RGB_FULL_G22_P709;
    // 线路编码与线路的 CSC 只给 YUV 平面的矩阵选择用，取法与翻页写表相同：编码取本口记下的线路编码
    // （Wire 记录没写过时按 RGB），CSC 取自本源的输出色彩空间。
    Groups[g].Encoding = RkgDispWireEncodingNow(Disp, Port);
    Groups[g].WireCsc = RkgDispCalcYuvCsc(Disp->Tgt[Port].SetTimingColorSpace);
    // 还没提交过模式时用已生效的口模式作为最后的处理：核对可能在第一次 Commit 之前被问一次。
    // 这里按端口号取，不按源号：扩展时源 1 在端口 0，它的模式不一定提交过，但端口 0 已生效的模式可以判矩形。
    if (Groups[g].ModeWidth == 0u || Groups[g].ModeHeight == 0u) {
      if (Port == RKG_DISP_PORT0 && Disp->Port0.Port0AppliedValid != 0) {
        Groups[g].ModeWidth = Disp->Port0.Port0Applied.HDisplay;
        Groups[g].ModeHeight = Disp->Port0.Port0Applied.VDisplay;
      } else if (Port == RKG_DISP_PORT1 && Disp->Port1.Port1AppliedValid != 0) {
        Groups[g].ModeWidth = Disp->Port1.Port1Applied.HDisplay;
        Groups[g].ModeHeight = Disp->Port1.Port1Applied.VDisplay;
      }
    }
    Groups[g].PlaneCount = PerSrc[Source];
    Groups[g].Planes = &Planes[Off[Source]];
    Groups[g].Global = &Global[Off[Source]];
    Groups[g].Pool = (Mode == RKG_DISP_MPO_MODE_POOL) ? &Pools[g] : NULL;
    Groups[g].Post = (PostHas[Source] != 0u) ? &PostIn[Source] : NULL;
    // 层 0 的目标矩形按本口的窗口几何记录复合到本口有效区（RkgDispCalcMpoLayer0Geom）；没有记录或正赶上
    // 改写（序号是奇数或两次不同）时按 1:1 复合。读法与翻页相同：任意 IRQL，不拿锁。
    Groups[g].DeskGeom = (Port < RKG_DISP_PORT_COUNT && RkgDispDeskGeomReadOk(Disp, Port, &DeskGeomBuf[g]) != 0u)
                             ? &DeskGeomBuf[g] : NULL;
  }
  // 填写平面并核对目标 2 的层 0 约束：格式存放在分配记录中，核对入参仅含分配句柄，无法读取记录时输出含句柄与状态码的原因
  RtlZeroMemory(Planes, sizeof(Planes));
  RtlZeroMemory(Global, sizeof(Global));
  for (i = 0; i < Count; i++) {
    P = pCheck->ppPlanes[i];
    Source = (ULONG)P->VidPnSourceId;
    AllocSt = RkgAllocQueryFlip(P->hAllocation, Dev, &Alloc);
    if (!NT_SUCCESS(AllocSt)) {
      uint32_t Win = (DpOnly[Source] != 0u)
                         ? 0u
                         : RkgDispMpoWindowForLayer(&Pools[Grp[Source]], (uint32_t)P->LayerIndex);

      // 同一个原因（字段码 Format）只写第一次；句柄与状态码只在第一次那行后面补一行
      if (RkgDispMpoLogReject(pCheck, Disp, Source, i, (ULONG)P->LayerIndex, Win, RKG_DISP_MPO_F_FORMAT, 0,
                              "allocation record not readable", TRUE)) {
        GpuLog('W', "disp.mpo: check source %lu plane %lu allocation %p: no driver record (0x%08lx)",
               Source, i, P->hAllocation, (ULONG)AllocSt);
      }
      return STATUS_SUCCESS;
    }
    if (DpOnly[Source] != 0u) {
      uint32_t DpOutCs = (Disp->Tgt[RKG_DISP_TGT_DP].SetTimingValid != 0u)
                             ? (uint32_t)Disp->Tgt[RKG_DISP_TGT_DP].SetTimingColorSpace
                             : RKG_DISP_MPO_CS_RGB_FULL_G22_P709;

      RkgDispMpoPlaneFromAttr(&P->PlaneAttributes, (uint32_t)P->LayerIndex, RKG_DISP_WIN_CLUSTER0, &Alloc, &DpPlane);
      DpModeW = Disp->Src[Source].Mode.Width;
      DpModeH = Disp->Src[Source].Mode.Height;
      if ((DpModeW == 0u || DpModeH == 0u) && Disp->DpTgt.DpAppliedValid != 0) {
        DpModeW = Disp->DpTgt.DpApplied.HDisplay;
        DpModeH = Disp->DpTgt.DpApplied.VDisplay;
      }
      if (RkgDispCalcMpoDpPrimaryCheck((uint32_t)Source, DpModeW, DpModeH, DpOutCs, &DpPlane, &Out) ==
          RKG_DISP_MPO_CHK_REJECT) {
        pCheck->ReturnInfo.FailingPlane = i & 0xFu;
        RkgDispMpoLogRejectEx(pCheck, Disp, Source, i, (ULONG)P->LayerIndex, 0, Out.Field, Out.Value, Out.Why, TRUE,
                              &Out);
        return STATUS_SUCCESS;
      }
      continue;
    }
    Pos = Off[Source] + Fill[Source];
    Fill[Source]++;
    Global[Pos] = (uint32_t)i;
    // 窗口按本组的池与层号给；核对请求只列要开的平面，关着的平面不在表里
    RkgDispMpoPlaneFromAttr(&P->PlaneAttributes, (uint32_t)P->LayerIndex,
                            RkgDispMpoWindowForLayer(&Pools[Grp[Source]], (uint32_t)P->LayerIndex), &Alloc,
                            &Planes[Pos]);
    // 源同时复制到目标 2（掩码 0x5、0x6、0x7）时，层 0 同样须满足 CLUSTER0 的整幅 1:1 约束，否则目标 2 无法扫描同一区域。
    if ((Disp->Src[Source].TargetMask & RKG_DISP_TGT_BIT_DP) != 0u) {
      uint32_t DpOutCs = (Disp->Tgt[RKG_DISP_TGT_DP].SetTimingValid != 0u)
                             ? (uint32_t)Disp->Tgt[RKG_DISP_TGT_DP].SetTimingColorSpace
                             : RKG_DISP_MPO_CS_RGB_FULL_G22_P709;

      if (RkgDispCalcMpoDpPrimaryCheck((uint32_t)Source, Groups[Grp[Source]].ModeWidth, Groups[Grp[Source]].ModeHeight,
                                       DpOutCs, &Planes[Pos], &Out) == RKG_DISP_MPO_CHK_REJECT) {
        pCheck->ReturnInfo.FailingPlane = i & 0xFu;
        RkgDispMpoLogRejectEx(pCheck, Disp, Source, i, (ULONG)P->LayerIndex, Planes[Pos].Window, Out.Field, Out.Value,
                              Out.Why, TRUE, &Out);
        return STATUS_SUCCESS;
      }
    }
  }
  // 层 1、层 2 分到池里的哪个窗口：按这一次调用的平面表分派（与核对、翻页同一个函数），写进各平面的窗口，
  // 组内核对据它核"层号与窗口对得上"。分派失败时不动窗口，交给组内核对按同一个函数拒绝并写原因。
  for (g = 0; g < GroupCount; g++) {
    RKG_DISP_MPO_ASSIGN Asg;

    Source = Order[g];
    if (Groups[g].Pool == NULL ||
        RkgDispCalcMpoAssignPlanes(Groups[g].Pool, &Planes[Off[Source]], PerSrc[Source], &Asg) !=
            RKG_DISP_MPO_AS_OK) {
      continue;
    }
    for (i = 0; i < PerSrc[Source]; i++) {
      Pl = &Planes[Off[Source] + i];
      if (Pl->Enabled != 0u && Pl->LayerIndex >= 1u && Pl->LayerIndex <= RKG_DISP_MPO_AS_LAYERS) {
        Pl->Window = Asg.Win[Pl->LayerIndex - 1u];
      }
    }
  }
  // 逐组核对：仅含单接目标 2 的源时 GroupCount 为 0（上面已逐平面核过）；含 HDMI 组时任一组拒就整次拒。
  if (GroupCount != 0u) {
    GroupsIn.GroupCount = (uint32_t)GroupCount;
    GroupsIn.Groups = Groups;
    // 翻页（RkgDispMpoFlipPrepare 与翻页本体）按平面原值写窗口，不按折算后的目标矩形写：折算可行时也整次拒绝，
    // dwm 改为自己合成这一帧
    GroupsIn.PostFlip = 0u;
    R = RkgDispCalcMpoCheck3Groups(&GroupsIn, &Out);
  } else {
    R = RKG_DISP_MPO_CHK_OK;
  }
  if (R != RKG_DISP_MPO_CHK_REJECT) {
    // OK 与 OFF 都按支持处理：平面数非 0 但全关着时不写窗口（与平面数 0 同一种处理）
    if (RKG_DISP_TGT_DP < SrcCount && SrcTotal[RKG_DISP_TGT_DP] != 0u && InterlockedIncrement(&mDpCheckSeen) == 1) {
      // 源 2 的核对第一次放行时写一行：接受单平面（层 0），目标 2 没有叠加平面。
      GpuLog('I', "disp.mpo: check source 2 accepted: one plane on layer 0; target 2 (displayport) has no overlay plane, "
             "the desktop is scanned on cluster0");
    }
    pCheck->Supported = TRUE;
    pCheck->ReturnInfo.FailingPlane = 0;
    return STATUS_SUCCESS;
  }
  pCheck->Supported = FALSE;
  pCheck->ReturnInfo.FailingPlane = (ULONG)Out.Plane & 0xFu;
  Tail = (Mode == RKG_DISP_MPO_MODE_OFF) ? "Mpo 0: only the primary plane is allowed" : NULL;
  // 纯函数给的原因串（10 位线性、AFBC 平面遇到非 Cluster 窗口等）优先接在行尾
  if (Out.Why != NULL) {
    Tail = Out.Why;
  } else if (Out.WhyText[0] != '\0') {
    Tail = Out.WhyText;   // 叠加窗口分派的拒绝：原因串在结构里（带层号与窗口名）
  } else if (Out.Field == RKG_DISP_MPO_F_STRETCH && (Out.SrcW != Out.DstW || Out.SrcH != Out.DstH)) {
    // 缩放时因拉伸质量被拒：在取值后补源与目标的宽高，上板日志能直接判断是不是真缩放
    (VOID)RtlStringCbPrintfA(Why, sizeof(Why), "src %lux%lu dst %lux%lu", (ULONG)Out.SrcW, (ULONG)Out.SrcH,
                             (ULONG)Out.DstW, (ULONG)Out.DstH);
    Tail = Why;
  }
  // 带合成后参数的组：行尾另写这一项的两个矩形；平面的矩形（Details）是折算后的
  if (Out.Folded != 0u && Out.Source < RKG_DISP_MPO_SRC_COUNT && PostHas[Out.Source] != 0u) {
    Pc = &PostIn[Out.Source];
    (VOID)RtlStringCbPrintfA(PostTail, sizeof(PostTail), "%s%spost composition src %ld,%ld,%ld,%ld dst %ld,%ld,%ld,%ld "
                             "folded into the planes", (Tail != NULL) ? Tail : "", (Tail != NULL) ? "; " : "",
                             (LONG)Pc->SrcLeft, (LONG)Pc->SrcTop, (LONG)Pc->SrcRight, (LONG)Pc->SrcBottom,
                             (LONG)Pc->DstLeft, (LONG)Pc->DstTop, (LONG)Pc->DstRight, (LONG)Pc->DstBottom);
    Tail = PostTail;
  }
  RkgDispMpoLogRejectEx(pCheck, Disp, Out.Source, Out.Plane, Out.LayerIndex, Out.Win, Out.Field, Out.Value, Tail, TRUE,
                        &Out);
  return STATUS_SUCCESS;
}

// =====================================================================================================================
// 图层池的启用与撤回
// =====================================================================================================================
// 端口绑上桌面之后，池里的叠加窗口先过三条只读核对、做一次性写（Esmart 的窗口延迟），才交给翻页打开。窗口的
// 身份（两个 AXI 读通道号与总线号）由每帧翻页的写表写，与主线每次平面更新都写这三项相同
// [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1352-1356]。
// 第一个口的 ESMART2 与 ESMART3 同在总线 1、开机读通道号相同（0x0C/0x0D），ESMART3 用读通道号表里的 0x0A/0x0B
// （读通道号表见 docs/external/vop2-hdmi/README.md）。
// 调用点：第二个口在 RkgDispLayerBindCommon 的末尾启用（入口 RkgDispLayerBindGeom）、在 RkgDispLayerUnbind 的开头
// 撤回；第一个口只在 HwCursor = 0 时归池，在 RkgDispCursorStart / RkgDispCursorStop 与整组写回之后的
// RkgDispCursorAfterRestore 里启用与撤回。
// 全部在 PASSIVE 做，调用方持 Disp->Lock（设备启停那两个调用点不拿锁，那时没有别的写入方）。
// 蓝屏那一路是例外：RkgDispMpoBsClose 只写 WIN_EN 与 CFG_DONE，不等待、不拿锁、不分配、不写日志。
//
// "能不能启用"的三条判据与一次性写都在 dispout_mpo_calc.c 里，纯函数、不访问硬件：
//   RkgDispCalcMpoPoolOpen 按顺序判三条（窗口关着、电源域开着、读通道号与同总线的桌面窗口不同）；
//   RkgDispCalcMpoPoolInit 给一次性写（Esmart 的 SMART_DLY_NUM 一字节，值已对时 0 笔；Cluster 0 笔）。
// 放纯函数的理由：这些取值能用开发板上的读数在主机上逐位核对（test/disp/mpo_win.c 的 M6 enable），
// 驱动这边只剩读寄存器、写原因与写寄存器。

// 没有启用的原因（每个口每个原因只写第一次，之后只计数）。
#define RKG_DISP_MPO_REJ_POOL         0u   // 池报不出两个平面（层序与归属不合、复制模式）
#define RKG_DISP_MPO_REJ_OPEN         1u   // 窗口已经被别人打开：不动正在取数的窗口
#define RKG_DISP_MPO_REJ_PD           2u   // ESMART 电源域关着：写了读不回
#define RKG_DISP_MPO_REJ_IDS          3u   // 读通道号与同总线的桌面窗口相同（重叠）：桌面在取数，不改它的号

// 写一个 VOP2 寄存器（经访问层，同时记进软件缓存；没映射或偏移越界时什么都不做）。窗口块在 Cluster 域关着（PwrPdOff）时
// 不写：整笔丢弃，调用方的记录照旧更新（点亮路径开域之后按记录重写窗口）。
static VOID
RkgDispMpoWrite (PRKG_DISP Disp, uint32_t Off, uint32_t Val)
{
  if (Off >= RKG_DISP_VOP2_WIN_BLOCK_FIRST && Off < RKG_DISP_VOP2_WIN_BLOCK_END &&
      RkgDispPwrWindowBlocked(Disp, RKG_DISP_PWR_SKIP_MPO)) {
    return;
  }
  RkgDispVop2WriteReg(Disp, Off, Val);
}

// ---- 立体源的右视图窗口 -------------------------------------------------------------------------------------------
// 右视图不占叠加层号，也不进多平面翻页的完成记账；它只是池里第一个叠加窗口的一次借用。借用状态在 RKG_DISP 的
// StereoRightWin/Owner：VidPN 提交在 PASSIVE 借还，翻页在 DIRQL 只读。借用只预约窗口；还开着的叠加层由普通的
// 模式切换关窗规则与立体期间的能力让出处理，不能因为一次未成功的提交预约被提前关掉。

// 借本口池里的第一个叠加窗口：返回 TRUE 并把窗口号写进 *WinNo，借不到返回 FALSE。借用记录里"借到没有"看 StereoRightOwner
// （0 = 没借），不看窗口号：第一个叠加窗口可以是 CLUSTER0，编号就是 0。池里有没有这一项看 Pool.Planes（>= 2）。
// 同一种运行失败只写第一行，计数在 StereoRightReject。PASSIVE。
BOOLEAN
RkgDispMpoStereoBorrow (_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Port, _Out_ uint32_t *WinNo)
{
  RKG_DISP_MPO_POOL Pool;
  ULONG             Owner;
  ULONG             Borrowed;
  LONG              Old;

  if (WinNo == NULL) {
    return FALSE;
  }
  *WinNo = 0u;
  if (Disp == NULL || Source >= RKG_DISP_SRC_COUNT || Port >= RKG_DISP_PORT_COUNT) {
    return FALSE;
  }
  Owner = Source + 1u;
  Borrowed = (ULONG)InterlockedCompareExchange(&Disp->Plane.StereoRightOwner[Port], 0, 0);
  if (Borrowed != 0u) {
    if (Borrowed == Owner) {
      *WinNo = (uint32_t)InterlockedCompareExchange(&Disp->Plane.StereoRightWin[Port], 0, 0);
      return TRUE;                             // 同一个源重复进入：幂等
    }
    InterlockedIncrement(&Disp->Plane.StereoRightReject[Port]);
    return FALSE;
  }
  // 池按寄存器现值的两笔算（Mpo = 1、NoTopology = 0）：右视图要占的是硬件现在这一格。不按"目标 2 不在已提交拓扑"
  // 的布局算——目标 2 在拓扑时 CLUSTER0 归 VP0 作它的桌面，按那个布局会借到 CLUSTER0，右视图的写表与归还就落到
  // 目标 2 的桌面窗口上。有没有第一个叠加窗口看池的平面数（0 是 CLUSTER0 的合法编号，不能按编号判）。
  if (RkgDispMpoPoolCalcAs(Disp, (uint32_t)Port, 1u, 0u, &Pool) != RKG_DISP_MPO_POOL_OK || Pool.Planes < 2u) {
    if (InterlockedIncrement(&Disp->Plane.StereoRightReject[Port]) == 1) {
      GpuLog('W', "disp.mpo: stereo source %lu port %lu: the first overlay window cannot be borrowed (pool state %lu "
             "reason %s, %lu plane(s)); the stereo commit fails", Source, Port, (ULONG)Pool.State,
             RkgDispCalcMpoPoolName(Pool.Reason), (ULONG)Pool.Planes);
    }
    return FALSE;
  }
  // 这里只预约窗口，不关还开着的叠加层：提交失败时立体前的叠加状态不能因为一次预约被改写。普通模式切换
  // 翻页按 WDK 规则会关掉非主平面；立体期间能力核对已回答不支持叠加平面，右窗写表本身也写全部身份与使能位。
  Old = InterlockedCompareExchange(&Disp->Plane.StereoRightOwner[Port], (LONG)Owner, 0);
  if (Old != 0) {
    InterlockedIncrement(&Disp->Plane.StereoRightReject[Port]);
    return FALSE;
  }
  InterlockedExchange(&Disp->Plane.StereoRightWin[Port], (LONG)Pool.Overlay.Win);
  GpuLog('I', "disp.mpo: stereo source %lu port %lu: right view borrows overlay %s (slot %lu, vp %lu); overlay planes "
         "yield while stereo is active", Source, Port, RkgDispMpoWinName(Pool.Overlay.Win), (ULONG)Pool.Overlay.Slot,
         (ULONG)Pool.Vp);
  *WinNo = Pool.Overlay.Win;                     // 可以是 CLUSTER0（编号 0）：借到没有看返回值
  return TRUE;
}

// 关一个借来的右视图窗口，不改借用记录。返回 TRUE = 关窗写组发出、CFG_DONE 自清且使能位读回为 0；电源块、窗口参数
// 不合格、写组发不出或读回仍开着都返回 FALSE。PASSIVE。
BOOLEAN
RkgDispMpoStereoRightClose (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ uint32_t Window)
{
  RKG_DISP_LAYER_WIN   Win;
  RKG_DISP_WIN_WRITE   CW[2];
  RKG_DISP_VOP2_SETTLE Settle;
  uint32_t             Cl;
  uint32_t             CtrlOff;
  uint32_t             MstOff;
  uint32_t             N;
  uint32_t             Rb;

  // 不看 Window 是不是 0：借来的可能是 CLUSTER0（编号就是 0），有没有窗口由调用方的借用记录说
  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT || RkgDispCalcLayerWindow(Window, &Win) == 0u ||
      RkgDispPwrWindowBlocked(Disp, RKG_DISP_PWR_SKIP_MPO)) {
    return FALSE;
  }
  Cl = RkgDispCalcMpoWinIsCluster(Window);
  if (RkgDispCalcMpoWinRegs(Window, &MstOff, &CtrlOff) == 0u) {
    return FALSE;
  }
  N = (Cl != 0u) ? RkgDispCalcMpoClusterCloseWrites(Window, CW, 2u) : RkgDispCalcMpoWinCloseWrites(Window, CW, 2u);
  if (N == 0u || !RkgDispVop2Settle(Disp, Port, CW, N, 0u, 0u, NULL, NULL, &Settle)) {
    return FALSE;
  }
  Rb = RkgDispMpoRead(Disp, Win.Offset + CtrlOff);
  return (BOOLEAN)((Rb & RKG_DISP_LAYER_WIN_EN) == 0u);
}

// 还本口的右视图窗口：关窗读回确认后才清借用记录。关窗不能确认而右窗写表已经发出过时，记录与硬件可能打开
// 的状态一起保留（StereoRightHwOpen = 1），池不能把这块窗口再分给别人；右窗从未发出过时只清预约记录。
// 没借或不是这个源借的时候是空操作。PASSIVE。
VOID
RkgDispMpoStereoReturn (_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Port)
{
  uint32_t WinNo;
  uint32_t WasOpen;
  ULONG    Owner;

  if (Disp == NULL || Source >= RKG_DISP_SRC_COUNT || Port >= RKG_DISP_PORT_COUNT) {
    return;
  }
  Owner = Source + 1u;
  // 借到没有看借用记录（Owner 非 0）：借来的窗口可以是 CLUSTER0（编号 0）
  if ((ULONG)InterlockedCompareExchange(&Disp->Plane.StereoRightOwner[Port], 0, 0) != Owner) {
    return;
  }
  WinNo = (uint32_t)InterlockedCompareExchange(&Disp->Plane.StereoRightWin[Port], 0, 0);
  WasOpen = (uint32_t)InterlockedCompareExchange(&Disp->Plane.StereoRightHwOpen[Port], 0, 0);
  if (RkgDispMpoStereoRightClose(Disp, Port, WinNo)) {
    InterlockedExchange(&Disp->Plane.StereoRightHwOpen[Port], 0);
    InterlockedExchange(&Disp->Plane.StereoRightWin[Port], 0);
    InterlockedExchange(&Disp->Plane.StereoRightOwner[Port], 0);
    GpuLog('I', "disp.mpo: stereo source %lu port %lu: right view overlay %s closed and returned", Source, Port,
           RkgDispMpoWinName(WinNo));
    return;
  }
  if (WasOpen != 0u) {
    InterlockedExchange(&Disp->Plane.StereoRightHwOpen[Port], 1);
    InterlockedIncrement(&Disp->Plane.StereoRightReject[Port]);
    GpuLog('W', "disp.mpo: stereo source %lu port %lu: right view overlay %s close is not confirmed; the borrow and "
           "the possibly-open hardware state are kept together, the pool window is not reused", Source, Port,
           RkgDispMpoWinName(WinNo));
    return;
  }
  InterlockedExchange(&Disp->Plane.StereoRightWin[Port], 0);
  InterlockedExchange(&Disp->Plane.StereoRightOwner[Port], 0);
  GpuLog('W', "disp.mpo: stereo source %lu port %lu: right view overlay %s close is not confirmed, but no stereo "
         "right-view table had been issued; only the reservation record is returned", Source, Port,
         RkgDispMpoWinName(WinNo));
}

// 排右视图窗口的写表。Window 必须是本口池里的第一个叠加窗口；Pa 是右视图的扫描起点。目标矩形是
// (0, RightLine, Width, RightLine + Height)，源矩形是整个右视图，不缩放。只算不写；提交归调用方。
uint32_t
RkgDispMpoStereoRightWrites (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ uint32_t Window, _In_ uint32_t Format,
                             _In_ uint32_t Pitch, _In_ uint32_t Width, _In_ uint32_t Height, _In_ uint32_t RightLine,
                             _In_ ULONG64 Pa, _Out_writes_(Max) RKG_DISP_WIN_WRITE *Out, _In_ uint32_t Max)
{
  RKG_DISP_MPO_POOL Pool;
  uint32_t          Enc;
  uint32_t          Csc;
  uint32_t          ScreenH;

  // Window 可以是 CLUSTER0（编号 0）：与池的第一个叠加窗口比对，不按编号判有没有。池按寄存器现值算
  // （NoTopology = 0，与借用那一处同一笔）：目标 2 在拓扑时第二个口的第一层叠加按现值是 ESMART0，不是 CLUSTER0。
  if (Disp == NULL || Out == NULL || Port >= RKG_DISP_PORT_COUNT || Width == 0u || Height == 0u || RightLine == 0u) {
    return 0u;
  }
  if (RkgDispMpoPoolCalcAs(Disp, (uint32_t)Port, 1u, 0u, &Pool) != RKG_DISP_MPO_POOL_OK ||
      Pool.Overlay.Win != Window) {
    return 0u;
  }
  // 帧封装的有效区高 = 左视图 Height + 右视图起始行 RightLine（右视图正好到有效区尾），不是 RightLine × 2：
  // RightLine 是二维总行数，含两个视图之间的有效空白。
  ScreenH = RightLine + Height;
  Enc = RkgDispWireEncodingNow(Disp, Port);
  Csc = RkgDispCalcYuvCsc(Disp->Tgt[Port].SetTimingColorSpace);
  if (RkgDispCalcMpoWinIsCluster(Window) != 0u) {
    RKG_DISP_MPO_CL_IN   In;
    RKG_DISP_MPO_CL_PLAN Plan;

    RtlZeroMemory(&In, sizeof(In));
    In.Window = Window;
    In.Format = Format;
    In.YrgbId = Pool.Overlay.YrgbId;
    In.UvId = Pool.Overlay.UvId;
    In.Pitch = Pitch;
    In.ScreenW = Width;
    In.ScreenH = ScreenH;
    In.SrcRight = (int32_t)Width;
    In.SrcBottom = (int32_t)Height;
    In.DstTop = (int32_t)RightLine;
    In.DstRight = (int32_t)Width;
    In.DstBottom = (int32_t)(RightLine + Height);
    In.Pa = Pa;
    In.SysStatus0 = RkgDispMpoRead(Disp, RKG_DISP_VOP2_SYS_STATUS0);
    In.Skip = RKG_DISP_SCALE_SKIP_NONE;
    In.BufW = Width;
    In.BufH = Height;
    In.CscWrite = 1u;
    In.Encoding = Enc;
    In.Csc = Csc;
    if (RkgDispCalcMpoClusterOpenWrites(&In, &Plan) != RKG_DISP_MPO_CL_OK || Plan.Writes > Max) {
      return 0u;
    }
    RtlCopyMemory(Out, Plan.W, Plan.Writes * sizeof(Out[0]));
    return Plan.Writes;
  }
  {
    RKG_DISP_MPO_WIN_IN   In;
    RKG_DISP_MPO_WIN_PLAN Plan;

    RtlZeroMemory(&In, sizeof(In));
    In.Window = Window;
    In.Format = Format;
    In.YrgbId = Pool.Overlay.YrgbId;
    In.UvId = Pool.Overlay.UvId;
    In.Bus = Pool.Overlay.Bus;
    In.Encoding = Enc;
    In.Csc = Csc;
    In.Pitch = Pitch;
    In.StretchQuality = RKG_DISP_MPO_SQ_HIGH;
    In.ScreenW = Width;
    In.ScreenH = ScreenH;
    In.SrcRight = (int32_t)Width;
    In.SrcBottom = (int32_t)Height;
    In.DstTop = (int32_t)RightLine;
    In.DstRight = (int32_t)Width;
    In.DstBottom = (int32_t)(RightLine + Height);
    In.Pa = Pa;
    In.Layout = RKG_DISP_MPO_LAYOUT_LINEAR;
    In.BufW = Width;
    In.BufH = Height;
    if (RkgDispCalcMpoWindowWrites(&In, &Plan) != RKG_DISP_MPO_WIN_OK || Plan.Writes > Max) {
      return 0u;
    }
    RtlCopyMemory(Out, Plan.W, Plan.Writes * sizeof(Out[0]));
    return Plan.Writes;
  }
}

// 一个口没启用叠加窗口时的日志：写出对象（口、窗口）、字段（层序与归属、窗口状态、电源域、读通道号）与取值。
// 同一个口的同一个原因只写第一次，之后只靠 MpoPoolRejects 计数。
static VOID
RkgDispMpoPoolReject (PRKG_DISP Disp, ULONG Port, ULONG Reason, PCSTR Text)
{
  if (InterlockedIncrement(&Disp->Plane.MpoPoolRejects[Port][Reason]) == 1) {
    GpuLog('W', "disp.mpo: port %lu overlay not enabled: %s (Mpo %lu); no register written",
           Port, Text, Disp->Plane.Mpo);
  }
}

// 启用本口的叠加窗口：核对池里那个窗口能不能交给翻页，再做一次性写（Esmart 的窗口延迟），记"已启用"。
// 窗口的身份（两个读通道号与总线号）、内容与 WIN_EN 都由每帧翻页的写表写，启用不写它们
// [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1352-1356]。
// 顺序：算池 → 三条只读核对 → 一次性写（值没变时不写）与 CFG_DONE → 读回 → 记"已启用"。
// 任何一条核对不过时一个寄存器都不写，原因按（口，原因）只写第一次。
// 读通道号的核对保留：同一条总线上开着的桌面窗口正在取数，叠加窗口的号与它相同时一起取错数据，这时不启用。
_Use_decl_annotations_
VOID
RkgDispMpoPoolEnable (PRKG_DISP Disp, ULONG Port)
{
  RKG_DISP_MPO_POOL          Pool;
  RKG_DISP_LAYER_WIN         Win;
  RKG_DISP_MPO_OPEN_IN       Open;
  RKG_DISP_MPO_POOL_INIT     Init;
  uint32_t                   State;
  uint32_t                   Slot;
  uint32_t                   WinNo;
  uint32_t                   Cl;
  uint32_t                   MstOff;
  uint32_t                   CtrlOff;
  uint32_t                   SysStatus0;
  uint32_t                   Gate;
  uint32_t                   Power;
  uint32_t                   Dly;
  uint32_t                   RbDly;
  ULONG                      Polls;
  ULONG                      Ms;
  BOOLEAN                    Ok;
  CHAR                       Text[160];

  if (Disp == NULL || Disp->Vop2 == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return;
  }
  if (Disp->Plane.Mpo == 0) {
    return;                                  // 开关为 0 时一个叠加平面都不报，不动寄存器、不记日志
  }
  if (RkgDispPwrWindowBlocked(Disp, RKG_DISP_PWR_SKIP_MPO)) {
    return;                                  // Cluster 域关着（PwrPdOff）：窗口块不读写（原因行写一次），点亮路径开域后再启用
  }
  State = RkgDispMpoPoolCalc(Disp, Port, Disp->Plane.Mpo, &Pool);
  if (State != RKG_DISP_MPO_POOL_OK || RkgDispCalcLayerWindow(Pool.Overlay.Win, &Win) == 0) {
    (VOID)RtlStringCbPrintfA(Text, sizeof(Text), "the pool gives no overlay window (desktop %s slot %lu, slots %lu..%lu, "
                             "owner %lu): %s", RkgDispMpoWinName(Pool.Desktop.Win), (ULONG)Pool.Desktop.Slot,
                             (ULONG)Pool.FirstSlot, (ULONG)Pool.LastSlot, (ULONG)Pool.Owner,
                             RkgDispCalcMpoPoolName(Pool.Reason));
    RkgDispMpoPoolReject(Disp, Port, RKG_DISP_MPO_REJ_POOL, Text);
    return;
  }
  SysStatus0 = RkgDispMpoRead(Disp, RKG_DISP_VOP2_SYS_STATUS0);
  // 池里的两个叠加窗口各走一遍：窗口关着、电源域开着、读通道号与同总线的桌面（和另一个叠加窗口）不撞，
  // 然后做一次性写。第二个窗口在两个口上都有布局给：第一个口是 ESMART2 桌面的 CLUSTER2、CLUSTER2 桌面的 ESMART2，
  // 第二个口是 CLUSTER1 桌面的 ESMART0、ESMART0 桌面的 CLUSTER0，还有 CLUSTER0 归它时的 CLUSTER0 与 ESMART0。
  // CLUSTER0 的窗口编号就是 0，所以不按"0 = 这一格没有窗口"判：有没有这一格看池报的平面数（两个平面时只有层 1）。
  for (Slot = 0; Slot < 2; Slot++) {
    if (Pool.Planes < 2u + Slot) {
      continue;                              // 这张布局没有这一格
    }
    WinNo = (Slot == 0) ? Pool.Overlay.Win : Pool.Overlay2.Win;
    if (Disp->Plane.MpoOverlayOn[Port][Slot] != 0) {
      continue;                              // 这一格已经启用过
    }
    if (RkgDispCalcLayerWindow(WinNo, &Win) == 0) {
      continue;
    }
    Cl = RkgDispCalcMpoWinIsCluster(WinNo);
    (VOID)RkgDispCalcMpoWinRegs(WinNo, &MstOff, &CtrlOff);
    // 三条只读核对交给纯函数判，顺序就是这三条：窗口关着、电源域开着、读通道号不撞。开着的窗口可能正在取数；Cluster 的电源位与 Esmart 不同，单独用 ClusterPower 判
    // （父域 CLUSTER0 加本窗口），这里的两个 Esmart 电源位传 0 让它跳过。
    RtlZeroMemory(&Open, sizeof(Open));
    Open.WinEn = RkgDispMpoRead(Disp, Win.Offset + CtrlOff) & RKG_DISP_LAYER_WIN_EN;
    Open.SysPdCtrl = (Cl != 0u) ? 0u : RkgDispMpoRead(Disp, RKG_DISP_VOP2_SYS_PD_CTRL);
    Open.SysStatus0 = (Cl != 0u) ? 0u : SysStatus0;
    Open.DeskBus = Pool.Desktop.Bus;
    Open.DeskYrgbId = Pool.Desktop.YrgbId;
    Open.DeskUvId = Pool.Desktop.UvId;
    Open.OverBus = (Slot == 0) ? Pool.Overlay.Bus : Pool.Overlay2.Bus;
    Open.OverYrgbId = (Slot == 0) ? Pool.Overlay.YrgbId : Pool.Overlay2.YrgbId;
    Open.OverUvId = (Slot == 0) ? Pool.Overlay.UvId : Pool.Overlay2.UvId;
    Gate = RkgDispCalcMpoPoolOpen(&Open);
    // 第二格的读通道号还要与第一格的比一遍：同一条总线上号撞了会一起取错数据。
    if (Gate == RKG_DISP_MPO_OPEN_OK && Slot == 1 && Pool.Overlay2.Bus == Pool.Overlay.Bus) {
      Open.DeskBus = Pool.Overlay.Bus;
      Open.DeskYrgbId = Pool.Overlay.YrgbId;
      Open.DeskUvId = Pool.Overlay.UvId;
      Gate = RkgDispCalcMpoPoolOpen(&Open);
    }
    if (Gate == RKG_DISP_MPO_OPEN_WIN_EN) {
      (VOID)RtlStringCbPrintfA(Text, sizeof(Text), "%s is already on (slot %lu, ctrl @0x%04lx 0x%08lx), the window is left "
                               "as it is", RkgDispMpoWinName(WinNo),
                               (ULONG)((Slot == 0) ? Pool.Overlay.Slot : Pool.Overlay2.Slot),
                               (ULONG)(Win.Offset + CtrlOff), (ULONG)RkgDispMpoRead(Disp, Win.Offset + CtrlOff));
      RkgDispMpoPoolReject(Disp, Port, RKG_DISP_MPO_REJ_OPEN, Text);
      continue;
    }
    if (Gate == RKG_DISP_MPO_OPEN_PD) {
      (VOID)RtlStringCbPrintfA(Text, sizeof(Text), "esmart power domain off (sys_pd_ctrl 0x%08lx bit7 %lu, sys_status0 "
                               "0x%08lx bit15 %lu)", (ULONG)Open.SysPdCtrl,
                               (ULONG)((Open.SysPdCtrl >> RKG_DISP_VOP2_SYS_PD_EN_BIT) & 1u), (ULONG)Open.SysStatus0,
                               (ULONG)((Open.SysStatus0 >> RKG_DISP_VOP2_ESMART_PD_STATUS_BIT) & 1u));
      RkgDispMpoPoolReject(Disp, Port, RKG_DISP_MPO_REJ_PD, Text);
      continue;
    }
    if (Gate == RKG_DISP_MPO_OPEN_IDS) {
      (VOID)RtlStringCbPrintfA(Text, sizeof(Text), "read ids 0x%02lx/0x%02lx are the same as %s on bus %lu "
                               "(0x%02lx/0x%02lx): the other window is reading, its ids are not changed",
                               (ULONG)Open.OverYrgbId, (ULONG)Open.OverUvId,
                               (Slot == 1) ? RkgDispMpoWinName(Pool.Overlay.Win) : RkgDispMpoWinName(Pool.Desktop.Win),
                               (ULONG)Open.DeskBus, (ULONG)Open.DeskYrgbId, (ULONG)Open.DeskUvId);
      RkgDispMpoPoolReject(Disp, Port, RKG_DISP_MPO_REJ_IDS, Text);
      continue;
    }
    if (Cl != 0u) {
      Power = RkgDispCalcMpoClusterPower(WinNo, SysStatus0);
      if (Power != RKG_DISP_MPO_CL_PD_OK) {
        (VOID)RtlStringCbPrintfA(Text, sizeof(Text), "cluster power check failed for %s (sys_status0 0x%08lx): %s",
                                 RkgDispMpoWinName(WinNo), (ULONG)SysStatus0, RkgDispCalcMpoClPowerName(Power));
        RkgDispMpoPoolReject(Disp, Port, RKG_DISP_MPO_REJ_PD, Text);
        continue;
      }
    }
    // 一次性写（纯函数给出）：Esmart 的窗口延迟一字节，值已经是 23 时不写；Cluster 不写。
    Dly = (Cl == 0u) ? RkgDispMpoRead(Disp, RKG_DISP_MPO_SMART_DLY_OFF) : 0u;
    if (RkgDispCalcMpoPoolInit(WinNo, Dly, &Init) != RKG_DISP_MPO_R_OK) {
      (VOID)RtlStringCbPrintfA(Text, sizeof(Text), "window %s is not a pool window", RkgDispMpoWinName(WinNo));
      RkgDispMpoPoolReject(Disp, Port, RKG_DISP_MPO_REJ_POOL, Text);
      continue;
    }
    Polls = 0;
    Ms = 0;
    Ok = TRUE;
    if (Init.Writes != 0u) {
      // 写组与本口 CFG_DONE 在中断同步里整笔做，与 DIRQL 的翻页串行
      RKG_DISP_VOP2_SETTLE Settle;

      (VOID)RkgDispVop2Settle(Disp, Port, Init.W, Init.Writes, 0u, 0u, NULL, NULL, &Settle);
      Ok = Settle.Ok;
      Polls = Settle.Polls;
      Ms = Settle.ElapsedMs;
    }
    RbDly = (Cl == 0u) ? RkgDispMpoRead(Disp, RKG_DISP_MPO_SMART_DLY_OFF) : 0u;
    Disp->Plane.MpoOverlayOn[Port][Slot] = 1;
    Disp->Plane.MpoOverlayWin[Port][Slot] = WinNo;
    if (Cl == 0u) {
      GpuLog((Ok && (Init.Writes == 0u || RbDly == Init.W[0].Val)) ? 'I' : 'W',
             "disp.mpo: port %lu overlay %s (vp %lu slot %lu) enabled: smart_dly @0x%03lx 0x%08lx -> 0x%08lx (delay %lu "
             "in byte %lu%s), commit %s (polls %lu %lu ms), readback 0x%08lx; read ids 0x%02lx/0x%02lx and bus %lu are "
             "written by every flip, the window stays closed until a flip opens it", Port, RkgDispMpoWinName(WinNo),
             (ULONG)Pool.Vp, (ULONG)((Slot == 0) ? Pool.Overlay.Slot : Pool.Overlay2.Slot),
             (ULONG)RKG_DISP_MPO_SMART_DLY_OFF, (ULONG)Dly, (ULONG)((Init.Writes != 0u) ? Init.W[0].Val : Dly),
             (ULONG)RKG_DISP_MPO_SMART_DLY, (ULONG)Init.Byte, (Init.Writes != 0u) ? "" : ", already that value, not written",
             (Init.Writes == 0u) ? "not needed" : (Ok ? "confirmed" : "TIMEOUT"), Polls, Ms, (ULONG)RbDly,
             (ULONG)Open.OverYrgbId, (ULONG)Open.OverUvId, (ULONG)Open.OverBus);
    } else {
      GpuLog('I', "disp.mpo: port %lu overlay %s (vp %lu slot %lu) enabled: nothing to write at enable (read ids "
             "0x%02lx/0x%02lx and bus %lu are written by every flip, the window delay keeps the boot value), the window "
             "stays closed until a flip opens it", Port, RkgDispMpoWinName(WinNo), (ULONG)Pool.Vp,
             (ULONG)((Slot == 0) ? Pool.Overlay.Slot : Pool.Overlay2.Slot), (ULONG)Open.OverYrgbId,
             (ULONG)Open.OverUvId, (ULONG)Open.OverBus);
    }
  }
}

// 清掉翻页记录里用这个窗口的层（任一源的层 1、层 2，按 MpoFlipWin 与它的有效位 MpoFlipWinOn 反查），回清掉的记录
// 个数。层属于哪个源以翻页写下的记录为准，不按当前的 Tgt[].Feed 推：扩展与复制互切时 Feed 可能已是新拓扑的值，
// 按它推会清掉另一个口在用的层。编号 0 是 CLUSTER0，所以"这一层有没有记录"看有效位，不看编号。调用方在中断同步里。
static ULONG
RkgDispMpoWinRecordsClear (PRKG_DISP Disp, uint32_t WinNo)
{
  ULONG Source;
  ULONG Layer;
  ULONG Cleared = 0;

  for (Source = 0; Source < RKG_DISP_MPO_SRC_COUNT; Source++) {
    for (Layer = 1; Layer <= RKG_DISP_MPO_FLIP_OVERLAYS; Layer++) {
      if ((InterlockedCompareExchange(&Disp->Plane.MpoFlipWinOn[Source], 0, 0) & (1L << Layer)) == 0) {
        continue;
      }
      if ((uint32_t)InterlockedCompareExchange((volatile LONG *)&Disp->Plane.MpoFlipWin[Source][Layer], 0, 0) == WinNo) {
        Cleared += RkgDispMpoRecordsClear(Disp, Source, Layer);
      }
    }
  }
  return Cleared;
}

typedef struct _RKG_DISP_MPO_WIN_CLEAR {
  PRKG_DISP Disp;
  uint32_t  WinNo;
} RKG_DISP_MPO_WIN_CLEAR;

static BOOLEAN
RkgDispMpoWinClearSync (PVOID Ctx)
{
  RKG_DISP_MPO_WIN_CLEAR *C = (RKG_DISP_MPO_WIN_CLEAR *)Ctx;

  (VOID)RkgDispMpoWinRecordsClear(C->Disp, C->WinNo);
  return TRUE;
}

// 关本口池里的一个叠加窗口：关窗口并提交，读回使能位。读通道号与总线号不写回：每帧翻页的写表写的是窗口表里固定的号，
// 下一次启用与翻页照样写全（主线撤平面也只关窗口）。返 TRUE = 窗口已关净（含本来就没开）。窗口按编号给：CLUSTER0 的
// 编号就是 0，所以这里不按"0 = 没有窗口"判，有没有这一格由启用记录给出。
// 撤回与 CLUSTER0 的搬口共用它。PASSIVE，调用方持 Disp->Lock（或设备启停的单线程里）。
_Use_decl_annotations_
BOOLEAN
RkgDispMpoPoolCloseWindow (PRKG_DISP Disp, ULONG Port, uint32_t WinNo)
{
  RKG_DISP_LAYER_WIN   Win;
  RKG_DISP_WIN_WRITE   CW[2];
  RKG_DISP_VOP2_SETTLE Settle;
  RKG_DISP_MPO_WIN_CLEAR C;
  uint32_t             Slot;
  uint32_t             Cl;
  uint32_t             MstOff;
  uint32_t             CtrlOff;
  uint32_t             N;
  uint32_t             Before;
  uint32_t             Rb;
  ULONG                Polls;
  ULONG                Ms;
  BOOLEAN              Ok;

  if (Disp == NULL || Disp->Vop2 == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return FALSE;
  }
  if (RkgDispPwrWindowBlocked(Disp, RKG_DISP_PWR_SKIP_MPO)) {
    return FALSE;                            // Cluster 域关着（PwrPdOff）：窗口块不读写（原因行写一次），记录留着，开域后再撤
  }
  if (RkgDispCalcLayerWindow(WinNo, &Win) == 0) {
    GpuLog('W', "disp.mpo: port %lu overlay window %lu has no register block, the window stays on; no writes", Port,
           (ULONG)WinNo);
    return FALSE;
  }
  Cl = RkgDispCalcMpoWinIsCluster(WinNo);
  (VOID)RkgDispCalcMpoWinRegs(WinNo, &MstOff, &CtrlOff);
  // 关窗口：Esmart 清 REGION0_CTRL 的 WIN_EN 一笔；Cluster 清 WIN_CTRL0 与 CLUSTER_CTRL 两个使能位
  N = (Cl != 0u) ? RkgDispCalcMpoClusterCloseWrites(WinNo, CW, 2u) : RkgDispCalcMpoWinCloseWrites(WinNo, CW, 2u);
  Before = RkgDispVop2ReadCached(Disp, Win.Offset + CtrlOff);
  // 写组与本口 CFG_DONE 在中断同步里整笔做，与 DIRQL 的翻页串行
  (VOID)RkgDispVop2Settle(Disp, Port, CW, N, 0u, 0u, NULL, NULL, &Settle);
  Ok = Settle.Ok;
  Polls = Settle.Polls;
  Ms = Settle.ElapsedMs;
  Rb = RkgDispMpoRead(Disp, Win.Offset + CtrlOff);
  GpuLog((Ok && N != 0u && (Rb & RKG_DISP_LAYER_WIN_EN) == 0) ? 'I' : 'W',
         "disp.mpo: port %lu overlay %s disabled: %s @0x%04lx 0x%08lx -> win_en 0 (%lu write(s)), commit %s "
         "(polls %lu %lu ms), readback 0x%08lx (win_en %lu); read ids and bus are not written back", Port,
         RkgDispMpoWinName(WinNo), (Cl != 0u) ? "win_ctrl0" : "region0_ctrl", (ULONG)(Win.Offset + CtrlOff),
         (ULONG)Before, (ULONG)N, Ok ? "confirmed" : "TIMEOUT", Polls, Ms, (ULONG)Rb,
         (ULONG)(Rb & RKG_DISP_LAYER_WIN_EN));
  // 清这一格的启用记录（窗口编号可能就是 0，所以按窗口号找格）
  for (Slot = 0; Slot < 2u; Slot++) {
    if (Disp->Plane.MpoOverlayOn[Port][Slot] != 0 && (uint32_t)Disp->Plane.MpoOverlayWin[Port][Slot] == WinNo) {
      Disp->Plane.MpoOverlayOn[Port][Slot] = 0;
      Disp->Plane.MpoOverlayWin[Port][Slot] = 0;
    }
  }
  // 撤回即清用这个窗口的层的编号记录，留着的话 DPC 一直报撤回前的层号（关输出、桌面解绑、复制模式进出都走到这里）。
  // 层按 MpoFlipWin 反查（RkgDispMpoWinRecordsClear）；清除经中断同步做，与读写这些记录的 ISR 与第 3 版翻页串行。
  C.Disp = Disp;
  C.WinNo = WinNo;
  RkgDispMpoRecSync(Disp, RkgDispMpoWinClearSync, &C);
  return (BOOLEAN)(Ok && N != 0u && (Rb & RKG_DISP_LAYER_WIN_EN) == 0);
}

// 撤回本口的叠加窗口：两个叠加格按层号从大到小撤（层 2 先、层 1 后），没启用的格是空操作。可重复调。
// 调用点：桌面解绑、关输出、复制模式进出、停设备。
_Use_decl_annotations_
VOID
RkgDispMpoPoolDisable (PRKG_DISP Disp, ULONG Port)
{
  LONG S;

  if (Disp == NULL || Disp->Vop2 == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return;
  }
  for (S = 1; S >= 0; S--) {
    if (Disp->Plane.MpoOverlayOn[Port][S] == 0) {
      continue;                              // 没启用：一笔不写
    }
    (VOID)RkgDispMpoPoolCloseWindow(Disp, Port, (uint32_t)Disp->Plane.MpoOverlayWin[Port][S]);
  }
}

// 停设备时关两个口的叠加窗口。排在两条线程退出之后、整组写回之前（RkgDispStop 的关表那一步调）。
_Use_decl_annotations_
VOID
RkgDispMpoPoolDisableAll (PRKG_DISP Disp)
{
  ULONG Port;

  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    RkgDispMpoPoolDisable(Disp, Port);
  }
}

// ---- 复位时关掉全部叠加窗口（超时恢复两个阶段、停止设备、蓝屏画面共用同一份清单，规则见 dispout_mpo.h） ----

// 下标约定（dispout_mpo.h 的 RKG_DISP_MPO_RESET_IN）：每口 0、1 是池启用记录，2 + 源 × 2 + 层 − 1 是翻页记录。
// 这里按叠加平面的源数（两个 HDMI 口）算，不按显示源数：目标 2（DP）没有叠加平面，也没有它的候选。
C_ASSERT(2u + RKG_DISP_MPO_SRC_COUNT * RKG_DISP_MPO_FLIP_OVERLAYS == RKG_DISP_MPO_RESET_CAND);

// 收集两个口的候选叠加窗口并读回各自的使能寄存器。任意 IRQL：只读记录与寄存器，不拿锁、不分配、不写日志。
// 把一个 stereo 借窗放进复位候选：已经在清单里时不重复；有空格才放，返回是否真的放入。只改输入清单，不写硬件。
static uint32_t
RkgDispMpoResetInsertStereo (RKG_DISP_MPO_RESET_IN *In, ULONG Port, uint32_t WinNo)
{
  ULONG Slot;

  // 编号 0 是 CLUSTER0：调用方按借用记录的有效位判"借到没有"，这里只按 WinOn 的位判空格。
  for (Slot = 0; Slot < RKG_DISP_MPO_RESET_CAND; Slot++) {
    if ((In->WinOn[Port] & (1u << Slot)) != 0u && In->Win[Port][Slot] == WinNo) {
      return 0u;
    }
  }
  for (Slot = 0; Slot < RKG_DISP_MPO_RESET_CAND; Slot++) {
    if ((In->WinOn[Port] & (1u << Slot)) == 0u) {
      In->Win[Port][Slot] = WinNo;
      In->WinOn[Port] |= 1u << Slot;
      return 1u;
    }
  }
  return 0u;
}

static VOID
RkgDispMpoResetGather (PRKG_DISP Disp, RKG_DISP_MPO_RESET_IN *In, uint32_t KeepActiveStereo)
{
  RKG_DISP_LAYER_WIN Win;
  uint32_t           MstOff;
  uint32_t           CtrlOff;
  uint32_t           WinNo;
  uint32_t           PortSel;
  uint32_t           Cl0Over;
  ULONG              Port;
  ULONG              Source;
  ULONG              Slot;

  RtlZeroMemory(In, sizeof(*In));
  // CLUSTER0 归 VP0 时它是目标 2（DP）的桌面窗口，不能进叠加窗口的候选（那条路由 RkgDispDpDeskClose 收尾）；
  // 归第二个口（VP1）时它是第一个口的第二个叠加窗口，与别的候选一样进清单——Win/WinOn 分得开编号 0，放得进。
  PortSel = (uint32_t)RkgDispVop2OvlRead(Disp, RKG_DISP_VOP2_OVL_PORT_SEL);
  Cl0Over = (RkgDispCalcLayerWinOwner(PortSel, RKG_DISP_WIN_CLUSTER0) != RkgDispPortHw[RKG_DISP_PORT0].Vp) ? 1u : 0u;
  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    RKG_DISP_MPO_POOL Pool;

    In->DeskWin[Port] = (uint32_t)Disp->Desk.DeskWin[Port];
    // 桌面窗口的记录有没有：本口有源在为它提供画面（建过显示上下文）才算，0 是 CLUSTER0 的编号、不能当"没有记录"
    if (Disp->Tgt[Port].Feed < RKG_DISP_SRC_COUNT) {
      In->DeskOn |= RKG_DISP_PORT_BIT(Port);
    }
    // 桌面窗口的混合器：本口关过叠加窗口时清单把它写回不透明（池只读两个层序寄存器的现值、不写日志：清单写回的
    // 就是硬件当前的桌面窗口。两种两笔的桌面槽与混合器同值，这里仍按现值取）
    (VOID)RkgDispMpoPoolCalcAs(Disp, (uint32_t)Port, 1u, 0u, &Pool);
    In->DeskMixOff[Port] = Pool.Desktop.MixerOff;
    for (Slot = 0; Slot < 2; Slot++) {
      if (Disp->Plane.MpoOverlayOn[Port][Slot] != 0) {
        In->Win[Port][Slot] = (uint32_t)Disp->Plane.MpoOverlayWin[Port][Slot];
        In->WinOn[Port] |= 1u << Slot;
      }
    }
  }
  // 翻页记录按源记：放进该源所在的口（与翻页写表取口同一个函数），提交用那个口的 CFG_DONE。
  for (Source = 0; Source < RKG_DISP_MPO_SRC_COUNT; Source++) {
    Port = RkgDispMpoSourcePort(Disp, Source, NULL);
    if (Port >= RKG_DISP_PORT_COUNT) {
      continue;                                  // 源不在拓扑里：翻页写表同样不给它写窗口
    }
    for (Slot = 0; Slot < RKG_DISP_MPO_FLIP_OVERLAYS; Slot++) {
      // 哪一层有窗口看 MpoFlipWinOn 的位：CLUSTER0 的编号就是 0，按编号判会把它漏掉（复位与蓝屏都关不掉它）
      if ((InterlockedCompareExchange(&Disp->Plane.MpoFlipWinOn[Source], 0, 0) & (1L << (Slot + 1u))) == 0) {
        continue;
      }
      if (Cl0Over == 0u &&
          (uint32_t)InterlockedCompareExchange((volatile LONG *)&Disp->Plane.MpoFlipWin[Source][Slot + 1u], 0, 0) ==
              RKG_DISP_WIN_CLUSTER0) {
        continue;                                  // CLUSTER0 归 VP0：它是目标 2 的桌面窗口，不关
      }
      In->Win[Port][2u + Source * RKG_DISP_MPO_FLIP_OVERLAYS + Slot] =
          (uint32_t)InterlockedCompareExchange((volatile LONG *)&Disp->Plane.MpoFlipWin[Source][Slot + 1u], 0, 0);
      In->WinOn[Port] |= 1u << (2u + Source * RKG_DISP_MPO_FLIP_OVERLAYS + Slot);
    }
  }
  // stereo 右窗不是叠加层。必须在翻页记录之后插入，否则翻页记录那一步会按固定下标把它覆盖掉。KeepActiveStereo
  // 只用于"窗口寄存器刚按软件状态重写"的单口复位：活动 stereo 右窗在那个写组里刚重写，不能再关掉；TDR、停止、
  // 显示复位与蓝屏传 0，借用记录还在时一律进关闭清单。owner 失效或源已离开立体的借用不受保留。
  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    uint32_t StereoWinNo = (uint32_t)InterlockedCompareExchange(&Disp->Plane.StereoRightWin[Port], 0, 0);
    ULONG    Owner = (ULONG)InterlockedCompareExchange(&Disp->Plane.StereoRightOwner[Port], 0, 0);
    uint32_t Active = (uint32_t)(Owner != 0u && Owner <= RKG_DISP_SRC_COUNT &&
                                 Disp->Src[Owner - 1u].Stereo != 0);

    // 借到没有看借用记录（Owner 非 0），不看 StereoRightWin 是不是 0：借来的窗口可以是 CLUSTER0
    if (Owner != 0u && (KeepActiveStereo == 0u || Active == 0u)) {
      (VOID)RkgDispMpoResetInsertStereo(In, Port, StereoWinNo);
    }
  }
  // 使能寄存器的块内偏移按窗口类别（Esmart 的 REGION0_CTRL、Cluster 的 WIN_CTRL0）
  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    for (Slot = 0; Slot < RKG_DISP_MPO_RESET_CAND; Slot++) {
      WinNo = In->Win[Port][Slot];
      if ((In->WinOn[Port] & (1u << Slot)) != 0u && RkgDispCalcLayerWindow(WinNo, &Win) != 0u &&
          RkgDispCalcMpoWinRegs(WinNo, &MstOff, &CtrlOff) != 0u) {
        In->Ctrl[Port][Slot] = RkgDispMpoRead(Disp, Win.Offset + CtrlOff);
      }
    }
  }
}

// 按清单写：Mask 是整字时直接写，否则读改写（关窗的笔只改使能位）。任意 IRQL：不等待提交自清。
static VOID
RkgDispMpoResetEmit (PRKG_DISP Disp, const RKG_DISP_MPO_RESET *R)
{
  uint32_t I;
  uint32_t Old;

  for (I = 0; I < R->Count && I < RKG_DISP_MPO_RESET_WRITES; I++) {
    if (R->W[I].Mask == RKG_DISP_LAYER_ANY) {
      RkgDispMpoWrite(Disp, R->W[I].Off, R->W[I].Val);
    } else {
      Old = RkgDispMpoRead(Disp, R->W[I].Off);
      RkgDispMpoWrite(Disp, R->W[I].Off, (Old & ~R->W[I].Mask) | (R->W[I].Val & R->W[I].Mask));
    }
  }
}

typedef struct _RKG_DISP_MPO_RESET_CTX {
  PRKG_DISP             Disp;
  ULONG                 Only;      // RKG_DISP_PORT_COUNT = 两个口；否则只复位这一个口
  uint32_t              KeepActiveStereo; // 单口恢复/写回复位：活动 stereo 右窗刚重写，不放进关闭清单
  RKG_DISP_MPO_RESET_IN In;
  RKG_DISP_MPO_RESET    Out;
  ULONG                 Cleared;   // 清掉的非 0 记录个数（日志用）
  BOOLEAN               Ran;       // 同步例程真的跑过
} RKG_DISP_MPO_RESET_CTX;

// 同步例程（中断同步里跑，DIRQL）：收集、排清单、清多平面记录、写寄存器。中断确认与翻页（第 3 版翻页也在中断同步里）
// 都排不进来，读到的记录与使能位是同一个时刻的。先清记录再写寄存器，与关窗那一处的次序一致。
// 清的是层 1、层 2 在待生效与已生效两笔里的编号和地址、收下记录，以及"这一层用哪个窗口"
// （RkgDispMpoRecordsClear）；层 0 的记录（Src[] 里的那一份）不动：桌面窗口照旧扫描，层 0 的翻页照旧确认。
// 被复位的口的层 0 状态（RkgDispMpoLayer0State，只提叠加层的翻页沿用它定桌面混合器）回到初值预乘 Alpha。
// 两个口一起复位时池启用记录（MpoOverlayOn）不动：窗口的身份（读通道号等）还在，下一次翻页仍然写内容与 WIN_EN。
// 只复位一个口（Only）时候选只取这个口的，记录只清这个口的池窗口与这个口上的源；池启用记录同时清掉，调用方随后按池
// 重新启用（整组写回与恢复重写了这个口的窗口寄存器）。
static BOOLEAN
RkgDispMpoResetSync (PVOID Ctx)
{
  RKG_DISP_MPO_RESET_CTX *C = (RKG_DISP_MPO_RESET_CTX *)Ctx;
  PRKG_DISP               Disp = C->Disp;
  ULONG                   Source;
  ULONG                   Layer;
  ULONG                   Port;
  ULONG                   Slot;
  BOOLEAN                 F1;

  C->Ran = TRUE;
  F1 = RkgDispPwrWindowBlocked(Disp, RKG_DISP_PWR_SKIP_MPO);
  if (F1 == FALSE) {
    RkgDispMpoResetGather(Disp, &C->In, C->KeepActiveStereo);
    if (C->Only < RKG_DISP_PORT_COUNT) {
      for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
        if (Port != C->Only) {
          RtlZeroMemory(C->In.Win[Port], sizeof(C->In.Win[Port]));
          RtlZeroMemory(C->In.Ctrl[Port], sizeof(C->In.Ctrl[Port]));
          C->In.WinOn[Port] = 0u;
          C->In.DeskOn &= ~RKG_DISP_PORT_BIT(Port);
        }
      }
    }
    (VOID)RkgDispCalcMpoResetWrites(&C->In, &C->Out);
  }
  if (C->Only < RKG_DISP_PORT_COUNT) {
    for (Slot = 0; Slot < 2u; Slot++) {
      if (Disp->Plane.MpoOverlayOn[C->Only][Slot] != 0) {
        C->Cleared += RkgDispMpoWinRecordsClear(Disp, Disp->Plane.MpoOverlayWin[C->Only][Slot]);
      }
      Disp->Plane.MpoOverlayOn[C->Only][Slot] = 0;
      Disp->Plane.MpoOverlayWin[C->Only][Slot] = 0;
    }
  }
  for (Source = 0; Source < RKG_DISP_MPO_SRC_COUNT; Source++) {
    if (C->Only < RKG_DISP_PORT_COUNT && RkgDispMpoSourcePort(Disp, Source, NULL) != C->Only) {
      continue;
    }
    for (Layer = 1; Layer <= RKG_DISP_MPO_FLIP_OVERLAYS; Layer++) {
      C->Cleared += RkgDispMpoRecordsClear(Disp, Source, Layer);
    }
  }
  // 层 0 的状态回到初值：复位之后叠加层都关了，复位前那一份（例如层 0 关着、画面只在叠加层上）不再对应任何画面。
  // 留着的话，复位之后第一笔只提叠加层的翻页会沿用"层 0 关着"，把桌面窗口混合成全透明。
  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    if (C->Only >= RKG_DISP_PORT_COUNT || Port == C->Only) {
      InterlockedExchange(&RkgDispMpoLayer0State[Port], (LONG)RKG_DISP_MPO_BLEND_ALPHA);
    }
  }
  if (F1 == FALSE) {
    RkgDispMpoResetEmit(Disp, &C->Out);
  }
  // 复位清单覆盖到的非活动 stereo 借用到此结束：活动借用保留给翻页/恢复重写；源已离开立体或 owner 失效时，
  // 复位已经负责关闭（或核到已关），这里同步清掉预约与硬件状态，避免一次关窗失败把池窗口永久占住。
  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    uint32_t WinNo = (uint32_t)InterlockedCompareExchange(&Disp->Plane.StereoRightWin[Port], 0, 0);
    ULONG    Owner = (ULONG)InterlockedCompareExchange(&Disp->Plane.StereoRightOwner[Port], 0, 0);
    uint32_t Active = (uint32_t)(Owner != 0u && Owner <= RKG_DISP_SRC_COUNT &&
                                 Disp->Src[Owner - 1u].Stereo != 0);
    uint32_t InList = 0u;

    // 借到没有看 Owner（借来的窗口可以是 CLUSTER0，编号 0）
    if (Owner == 0u || Active != 0u) {
      continue;
    }
    for (Slot = 0; Slot < RKG_DISP_MPO_RESET_CAND; Slot++) {
      if ((C->In.WinOn[Port] & (1u << Slot)) != 0u && C->In.Win[Port][Slot] == WinNo) {
        InList = 1u;
      }
    }
    if (InList != 0u) {
      InterlockedExchange(&Disp->Plane.StereoRightHwOpen[Port], 0);
      InterlockedExchange(&Disp->Plane.StereoRightWin[Port], 0);
      InterlockedExchange(&Disp->Plane.StereoRightOwner[Port], 0);
    }
  }
  return TRUE;
}

// 复位的执行：Only = RKG_DISP_PORT_COUNT 时两个口（RkgDispMpoPlanesReset），否则只这一个口（RkgDispMpoPortReset）。
// 在中断同步里做，中断没连上或同步没执行时直接做；回来后写一行日志。PASSIVE。
static VOID
RkgDispMpoResetRun (PGPU_DEVICE Dev, PRKG_DISP Disp, ULONG Only, uint32_t KeepActiveStereo, PCSTR Where)
{
  RKG_DISP_MPO_RESET_CTX C;
  CHAR                   Closed[192];   // 最多八个窗口（每个约 18 字符），超出时截断
  CHAR                   One[32];
  BOOLEAN                Synced = FALSE;
  ULONG                  Port;
  ULONG                  Slot;

  RtlZeroMemory(&C, sizeof(C));
  C.Disp = Disp;
  C.Only = Only;
  C.KeepActiveStereo = KeepActiveStereo;
  if (Dev != NULL && Dev->IrqConnected && RkgDxgkSynchronize(Dev, RkgDispMpoResetSync, &C) && C.Ran) {
    Synced = TRUE;
  }
  if (!C.Ran) {
    // 中断没连上或同步没执行：此刻没有中断确认会读这些记录（或者已经无法排除），直接做一遍
    (VOID)RkgDispMpoResetSync(&C);
  }
  Closed[0] = '\0';
  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    for (Slot = 0; Slot < RKG_DISP_MPO_RESET_CAND; Slot++) {
      if ((C.Out.ClosedOn[Port] & (1u << Slot)) == 0u) {
        continue;
      }
      (VOID)RtlStringCbPrintfA(One, sizeof(One), "%sport %lu %s", (Closed[0] != '\0') ? ", " : "", Port,
                               RkgDispMpoWinName(C.Out.Closed[Port][Slot]));
      (VOID)RtlStringCbCatA(Closed, sizeof(Closed), One);
    }
  }
  GpuLog('I', "disp.mpo: planes reset (%s): overlay windows closed: %s; %lu write(s), CFG_DONE on port mask 0x%lx; "
         "%lu overlay record(s) cleared, %lu record(s) equal to a desktop window left alone; desktop windows keep "
         "scanning (port 0 %s, port 1 %s); Mpo %lu, %s", (Where != NULL) ? Where : "?",
         (Closed[0] != '\0') ? Closed : "none (no overlay window was open)", (ULONG)C.Out.Count,
         (ULONG)C.Out.PortMask, C.Cleared, (ULONG)C.Out.DeskSkip, RkgDispMpoWinName(C.In.DeskWin[RKG_DISP_PORT0]),
         RkgDispMpoWinName(C.In.DeskWin[RKG_DISP_PORT1]), Disp->Plane.Mpo,
         Synced ? "synchronized with the interrupt" : "done directly (interrupt sync not available)");
}

// 复位时关掉两个口的全部叠加窗口并清掉多平面记录（声明处有调用点与约束）。PASSIVE。
_Use_decl_annotations_
VOID
RkgDispMpoPlanesReset (PGPU_DEVICE Dev, PCSTR Where)
{
  if (Dev == NULL || Dev->Disp == NULL || Dev->Disp->Vop2 == NULL) {
    return;                                    // 没有显示上下文（只渲染）或 VOP2 没映射：没有窗口可关
  }
  RkgDispMpoResetRun(Dev, Dev->Disp, RKG_DISP_PORT_COUNT, 0u, Where);
}

_Use_decl_annotations_
VOID
RkgDispMpoPortReset (PRKG_DISP Disp, ULONG Port, PCSTR Where)
{
  if (Disp == NULL || Disp->Vop2 == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return;
  }
  RkgDispMpoResetRun(Disp->Owner, Disp, Port, 1u, Where);
}

// 只关一个口的叠加窗口与记录，活动 stereo 右窗也关。与 RkgDispMpoPlanesReset 同一口径，只是不访问另一个口：
// 停止设备的两段把两个口的关窗口分开排在各自需要的时刻（第一个口在按快照写回之前，第二个口在自己的关输出之后）。
_Use_decl_annotations_
VOID
RkgDispMpoPlanesResetPort (PRKG_DISP Disp, ULONG Port, PCSTR Where)
{
  if (Disp == NULL || Disp->Vop2 == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return;
  }
  RkgDispMpoResetRun(Disp->Owner, Disp, Port, 0u, Where);
}

// 蓝屏：把两个口上还开着的叠加窗口关掉（与复位同一份清单），让蓝屏画面不被叠加平面盖住。清单认得出 CLUSTER0（窗口
// 编号 0），所以它当第一个口的第二个叠加窗口时也在这里关掉，不必另按归属补一次。
// 蓝屏路径在任意 IRQL 跑：不等待（不轮询自清）、不拿锁、不分配、不写日志，只写使能位与 CFG_DONE。
// 不改层序、读通道号与延迟，也不动任何记录：之后停止设备时撤回仍然走一遍（窗口已经是关的）。
_Use_decl_annotations_
VOID
RkgDispMpoBsClose (PRKG_DISP Disp)
{
  RKG_DISP_MPO_RESET_IN In;
  RKG_DISP_MPO_RESET    Out;

  if (Disp == NULL || Disp->Vop2 == NULL) {
    return;
  }
  RkgDispMpoResetGather(Disp, &In, 0u);
  (VOID)RkgDispCalcMpoResetWrites(&In, &Out);
  RkgDispMpoResetEmit(Disp, &Out);
}

// =====================================================================================================================
// 两个平面一笔提交
// =====================================================================================================================
// 第 3 版设扫描地址里带叠加层的那一条：层 0 照旧交给翻页本体（核对、写点与返回码与单平面逐项相同），层 1、层 2
// 是叠加平面，按层号对到池里的叠加窗口。这次没提层 0 时只写叠加窗口（dispout_flip.c 的只换叠加平面那一路）。
// 这个文件做三件事，都不访问层序与归属：
//   1. RkgDispMpoFlipPrepare：读叠加平面的分配记录、把段地址换算成 PA，再交给
//      纯函数 RkgDispCalcMpoFlipTable 排写清单。任何一条不合就整次拒绝、一笔不写，并写对象、字段与取值；
//   2. RkgDispMpoFlipEmit：把这批窗口寄存器按掩码读改写进去，不发 CFG_DONE——翻页本体紧接着写桌面地址与那一笔
//      CFG_DONE，两者同一个帧起点生效；
//   3. 两个设扫描地址 DDI 的拒绝行与通过行：计数、限频，DIRQL 时记进日志环由 DPC 写出。
// 为什么写点在翻页本体里：桌面与叠加要同一笔提交。写清单排在这里（要有池、分配记录与纯函数），写寄存器由翻页
// 一侧在 IssueBase 之前调一次，中间不隔别的东西。
// 上下文同翻页本体：中断同步里跑，不拿锁、不分配、不等待；日志行经日志环写出。

// 拒绝计数的格号：原因码各占一格，窗口写表的字段错另按字段码错开（原因码 RKG_DISP_MPO_FL_MAX 个，字段码 RKG_DISP_MPO_WF_MAX 个，共 44 格；
// 数组 MpoFlipRejects 每源 44 格，正好用满，越界的落到最后一格）。
static LONG
RkgDispMpoFlipSlot (uint32_t Reason, uint32_t Field)
{
  LONG Slot;

  if (Reason == RKG_DISP_MPO_FL_WINPLAN) {
    Slot = (LONG)RKG_DISP_MPO_FL_MAX + (LONG)Field;
  } else {
    Slot = (LONG)((Reason < RKG_DISP_MPO_FL_MAX) ? Reason : (RKG_DISP_MPO_FL_MAX - 1u));
  }
  return (Slot < 44) ? Slot : 43;
}

// ---- 拒绝行与通过行的记录 ----
// 一条记录记一次调用：先在栈上填好，再交给 RkgDispMpoFlipLogPut。DIRQL 下 GpuLog 丢弃，所以那时记进环、由 DPC
// 写出；PASSIVE 与 DISPATCH 直接写。平面按第 3 版的平面表逐项判空，最多记三个。

// 核对行里按层写窗口名：层 0 是桌面窗口；叠加层只有分派给了窗口时才写名字，没有窗口时写 none。窗口编号 0 是 CLUSTER0
// 的合法编号，所以"有没有窗口"看分派的 WinOn 位，不看编号。
static PCSTR
RkgDispMpoLayerWinName (ULONG Layer, uint32_t Win, const RKG_DISP_MPO_ASSIGN *Asg)
{
  if (Layer == 0u) {
    return RkgDispMpoWinName(Win);
  }
  if (Layer > RKG_DISP_MPO_AS_LAYERS || Asg == NULL || ((Asg->WinOn & (1u << (Layer - 1u))) == 0u)) {
    return "none";
  }
  return RkgDispMpoWinName(Win);
}

// 一个平面的记录：层号、输入标志与平面标志、上下文 0 的分配与段内地址，段内地址是第 2 段时换算出物理地址。
static VOID
RkgDispMpoLogFillPlanes (const RKG_DISP_MPO_CALL *Call, RKG_DISP_MPO_LOG_REC *Rec)
{
  const DXGK_MULTIPLANE_OVERLAY_PLANE3 *P;
  const DXGK_PRIMARYCONTEXTDATA        *Ctx;
  RKG_DISP_MPO_LOG_PLANE               *L;
  uint64_t                             Pa;
  uint32_t                             Form;
  ULONG                                i;

  Rec->Logged = 0;
  if (Call == NULL || Call->ppPlanes == NULL) {
    return;
  }
  for (i = 0; i < Call->PlaneCount && i < RKG_DISP_MPO_LOG_PLANES; i++) {
    L = &Rec->P[i];
    Rec->Logged = i + 1u;
    P = Call->ppPlanes[i];
    if (P == NULL) {
      L->Layer = MAXULONG;                     // 日志写 "null"
      continue;
    }
    L->Layer = (ULONG)P->LayerIndex;
    L->InFlags = (ULONG)P->InputFlags.Value;
    L->Flags = (ULONG)P->PlaneAttributes.Flags.Value;
    L->Contexts = (ULONG)P->ContextCount;
    L->PresentId = P->PresentId;
    L->Src[0] = (LONG)P->PlaneAttributes.SrcRect.left;
    L->Src[1] = (LONG)P->PlaneAttributes.SrcRect.top;
    L->Src[2] = (LONG)P->PlaneAttributes.SrcRect.right;
    L->Src[3] = (LONG)P->PlaneAttributes.SrcRect.bottom;
    L->Dst[0] = (LONG)P->PlaneAttributes.DstRect.left;
    L->Dst[1] = (LONG)P->PlaneAttributes.DstRect.top;
    L->Dst[2] = (LONG)P->PlaneAttributes.DstRect.right;
    L->Dst[3] = (LONG)P->PlaneAttributes.DstRect.bottom;
    // 下面几项只有原始参数行写出：按字段原样拷，不判取值
    L->Word4 = ((const ULONG *)P)[1];
    L->OutFlags = (ULONG)P->OutputFlags.Value;
    L->MaxLine = (ULONG)P->MaxImmediateFlipLine;
    L->PrivSize = (ULONG)P->DriverPrivateDataSize;
    L->Clip[0] = (LONG)P->PlaneAttributes.ClipRect.left;
    L->Clip[1] = (LONG)P->PlaneAttributes.ClipRect.top;
    L->Clip[2] = (LONG)P->PlaneAttributes.ClipRect.right;
    L->Clip[3] = (LONG)P->PlaneAttributes.ClipRect.bottom;
    L->Rotation = (ULONG)P->PlaneAttributes.Rotation;
    L->Blend = (ULONG)P->PlaneAttributes.Blend.Value;
    L->ColorSpace = (ULONG)P->PlaneAttributes.ColorSpaceType;
    L->Stretch = (ULONG)P->PlaneAttributes.StretchQuality;
    L->SdrWhite = (ULONG)P->PlaneAttributes.SDRWhiteLevel;
    L->DirtyCnt = (ULONG)P->PlaneAttributes.DirtyRectCnt;
    if (P->ContextCount == 0u || P->ppContextData == NULL || P->ppContextData[0] == NULL) {
      continue;
    }
    Ctx = P->ppContextData[0];
    L->Ctx = (ULONG64)(ULONG_PTR)Ctx->hContext;
    L->Segment = (ULONG)Ctx->SegmentId;
    L->Alloc = (ULONG64)(ULONG_PTR)Ctx->hAllocation;
    L->Addr = (ULONG64)Ctx->SegmentAddress.QuadPart;
    // 只换算首页：日志只要地址落在哪儿，整面是否在段内由翻页的核对判。就绪时段地址就是光圈的 IOVA，
    // 没有物理地址可换算，原样记进日志。
    Pa = 0;
    Form = RKG_SEG_FORM_NONE;
    if (L->Segment == RKG_SEG_APERTURE) {
      L->Pa = (ULONG64)L->Addr;
    }
  }
}

// 原始参数行（RKG_DISP_MPO_LOG_RAW）：第一行是调用本身的字段与分类，之后每个平面两行，字段按 SDK 结构的次序。
// 查看方法：在内核日志里搜 "disp.mpo: flip3 source N raw #"。
static VOID
RkgDispMpoRawWrite (const RKG_DISP_MPO_LOG_REC *R)
{
  const RKG_DISP_MPO_LOG_PLANE *L;
  CHAR                          Post[160];
  CHAR                          Line[80];
  ULONG                         i;

  Line[0] = '\0';
  if (R->RawPostLine != 0u) {
    (VOID)RtlStringCbPrintfA(Line, sizeof(Line), ", post composition change %lu of at most %lu", R->RawPostLine,
                             (ULONG)RKG_DISP_MPO_FLIP_POST_LINES);
  }
  if (R->RawPost != 0u) {
    (VOID)RtlStringCbPrintfA(Post, sizeof(Post), "%016llx (flags 0x%lx src %ld,%ld,%ld,%ld dst %ld,%ld,%ld,%ld rot %lu)",
                             R->RawPost, R->RawPostFlags, R->RawPostSrc[0], R->RawPostSrc[1], R->RawPostSrc[2],
                             R->RawPostSrc[3], R->RawPostDst[0], R->RawPostDst[1], R->RawPostDst[2], R->RawPostDst[3],
                             R->RawPostRot);
  } else {
    (VOID)RtlStringCbCopyA(Post, sizeof(Post), "none");
  }
  GpuLog('I', "disp.mpo: flip3 source %lu raw #%lu (%s; Mpo %lu, irql %lu%s): %lu plane(s), InputFlags 0x%lx OutputFlags "
         "0x%lx duration %lu target flip time %llu hdr metadata %016llx post composition %s",
         R->Source, R->Nth, RkgDispCalcMpoRawKindName(R->RawKind), R->Mpo, R->RawIrql, Line, R->PlaneCount,
         R->RawInFlags, R->RawOutFlags, R->RawDuration, R->RawTarget, R->RawHdr, Post);
  for (i = 0; i < R->Logged && i < RKG_DISP_MPO_LOG_PLANES; i++) {
    L = &R->P[i];
    if (L->Layer == MAXULONG) {
      GpuLog('I', "disp.mpo: flip3 source %lu raw #%lu plane %lu: null", R->Source, R->Nth, i);
      continue;
    }
    // 一个平面分两行写：一行超过日志单行上限（512 字节）会被截断
    GpuLog('I', "disp.mpo: flip3 source %lu raw #%lu plane %lu: layer %lu word@4 0x%08lx present id %llu InputFlags 0x%lx "
           "(enabled %lu) OutputFlags 0x%lx max immediate line %lu, ctx %lu hContext %016llx alloc %016llx seg %lu addr "
           "%016llx pa %016llx, private data %lu bytes",
           R->Source, R->Nth, i, L->Layer, L->Word4, L->PresentId, L->InFlags, L->InFlags & 1u, L->OutFlags, L->MaxLine,
           L->Contexts, L->Ctx, L->Alloc, L->Segment, L->Addr, L->Pa, L->PrivSize);
    GpuLog('I', "disp.mpo: flip3 source %lu raw #%lu plane %lu attributes: Flags 0x%lx src %ld,%ld,%ld,%ld dst "
           "%ld,%ld,%ld,%ld clip %ld,%ld,%ld,%ld rotation %lu blend %lu color space %lu stretch %lu sdr white %lu dirty "
           "rects %lu", R->Source, R->Nth, i, L->Flags, L->Src[0], L->Src[1], L->Src[2], L->Src[3], L->Dst[0], L->Dst[1],
           L->Dst[2], L->Dst[3], L->Clip[0], L->Clip[1], L->Clip[2], L->Clip[3], L->Rotation, L->Blend, L->ColorSpace,
           L->Stretch, L->SdrWhite, L->DirtyCnt);
  }
}

// 把一条记录写成日志行：第一行是这次调用（源、平面数、口，拒绝时加原因、字段、取值与返回码），之后每个平面一行。
static VOID
RkgDispMpoFlipLogWrite (const RKG_DISP_MPO_LOG_REC *R)
{
  const RKG_DISP_MPO_LOG_PLANE *L;
  CHAR                          Level = (R->Kind == RKG_DISP_MPO_LOG_REJECT) ? 'W' : 'I';
  PCSTR                         Kind = (R->Kind == RKG_DISP_MPO_LOG_REJECT) ? "rejected"
                                       : (R->Kind == RKG_DISP_MPO_LOG_SET) ? "set" : "pass";
  CHAR                          Port[8];
  CHAR                          Tail[384];
  CHAR                          Part[192];
  CHAR                          Pend[96];
  ULONG                         i;
  ULONG                         Gone;

  if (R->Kind == RKG_DISP_MPO_LOG_RAW) {
    RkgDispMpoRawWrite(R);
    return;
  }
  if (R->Kind == RKG_DISP_MPO_LOG_OVERWRITE) {
    GpuLog('W', "disp.mpo: source %lu layer %lu was submitted twice before one commit took effect (#%lu): present id "
           "%llu is replaced by present id %llu in the pending commit (write group tag %ld); only the later id is "
           "reported", R->Source, R->Layer, R->Nth, R->P[0].PresentId, R->P[1].PresentId, R->Value);
    return;
  }
  if (R->Port < RKG_DISP_PORT_COUNT) {
    (VOID)RtlStringCbPrintfA(Port, sizeof(Port), "%lu", R->Port);
  } else {
    (VOID)RtlStringCbCopyA(Port, sizeof(Port), "none");   // 还没求出口就拒了
  }
  if (R->Kind == RKG_DISP_MPO_LOG_DESK_ONLY) {
    // 只提层 0 的翻页改了层 0 的状态：写出改了前后的状态、这一次的桌面混合器与本口开着的叠加层
    GpuLog('I', "disp.mpo: flip3 source %lu port %s: layer 0 only, layer 0 %s -> %s, desktop mixer %s with "
           "overlay(s) 0x%lx open", R->Source, Port, RkgDispMpoLayer0Name(R->SetOld), RkgDispMpoLayer0Name(R->SetNew),
           RkgDispMpoLayer0Name(R->Reason), R->Close);
    return;
  }
  if (R->Kind == RKG_DISP_MPO_LOG_NOTE) {
    // 翻页的补充行：自由文字（层换窗口、关窗口、YUV 平面）
    GpuLog('I', "disp.mpo: flip%lu source %lu port %s: %s", R->Version, R->Source, Port, R->Why);
    return;
  }
  if (R->Kind == RKG_DISP_MPO_LOG_DESK_GEOM) {
    // 窗口的实际几何变了：层 0 由翻页一侧拼行，叠加层由路径换算日志拼行
    GpuLog('I', "disp.mpo: flip%lu source %lu port %s: %s", R->Version, R->Source, Port, R->Why);
    return;
  }
  if (R->Kind == RKG_DISP_MPO_LOG_SET) {
    // 关掉的每一层写这一笔给它的编号：它与同一笔的其余各层一起生效、一起报出；没有编号时生效后这一层不再报
    Tail[0] = '\0';
    Gone = R->SetOld & ~R->SetNew;
    for (i = 0; i < 2u; i++) {
      if ((Gone & (1u << i)) == 0u) {
        continue;
      }
      if (R->CloseId[i] != 0u) {
        (VOID)RtlStringCbPrintfA(Pend, sizeof(Pend), "close present id %llu pending (reported with the same commit "
                                 "once it takes effect)", R->CloseId[i]);
      } else {
        (VOID)RtlStringCbCopyA(Pend, sizeof(Pend), "no close present id (dropped once the close takes effect)");
      }
      (VOID)RtlStringCbPrintfA(Part, sizeof(Part), "; layer %lu closed, %s", i + 1u, Pend);
      (VOID)RtlStringCbCatA(Tail, sizeof(Tail), Part);
    }
    GpuLog(Level, "disp.mpo: flip%lu source %lu set #%lu (Mpo %lu): overlay layers 0x%lx -> 0x%lx, %lu plane(s) in the "
           "call, port %s, status 0x%08lx%s", R->Version, R->Source, R->Nth, R->Mpo, R->SetOld, R->SetNew,
           R->PlaneCount, Port, (ULONG)R->Status, Tail);
  } else if (R->Kind == RKG_DISP_MPO_LOG_REJECT) {
    GpuLog(Level, "disp.mpo: flip%lu source %lu rejected #%lu (Mpo %lu): %lu plane(s) in the call, port %s; plane %lu "
           "layer %lu, reason %s, field %s, value %ld (0x%08lx), status 0x%08lx%s%s", R->Version, R->Source, R->Nth,
           R->Mpo, R->PlaneCount, Port, R->Plane, R->Layer, RkgDispCalcMpoFlipName(R->Reason),
           RkgDispCalcMpoWinFieldName(R->Field), R->Value, (ULONG)R->Value, (ULONG)R->Status,
           (R->Why[0] != '\0') ? "; " : "", R->Why);
  } else {
    GpuLog(Level, "disp.mpo: flip%lu source %lu pass #%lu (Mpo %lu): %lu plane(s) in the call, port %s, overlay layers "
           "closed 0x%lx, status 0x%08lx", R->Version, R->Source, R->Nth, R->Mpo, R->PlaneCount, Port, R->Close,
           (ULONG)R->Status);
  }
  for (i = 0; i < R->Logged && i < RKG_DISP_MPO_LOG_PLANES; i++) {
    L = &R->P[i];
    if (L->Layer == MAXULONG) {
      GpuLog(Level, "disp.mpo: flip%lu source %lu %s #%lu plane %lu: null", R->Version, R->Source, Kind, R->Nth, i);
      continue;
    }
    GpuLog(Level, "disp.mpo: flip%lu source %lu %s #%lu plane %lu: layer %lu enabled %lu (InputFlags 0x%lx) Flags 0x%lx "
           "window %s, ctx %lu seg %lu alloc %016llx addr %016llx pa %016llx, src %ld,%ld,%ld,%ld dst %ld,%ld,%ld,%ld, "
           "present id %llu%s", R->Version, R->Source, Kind, R->Nth, i, L->Layer, L->InFlags & 1u, L->InFlags, L->Flags,
           RkgDispMpoWinName(L->Win), L->Contexts, L->Segment, L->Alloc, L->Addr, L->Pa, L->Src[0], L->Src[1],
           L->Src[2], L->Src[3], L->Dst[0], L->Dst[1], L->Dst[2], L->Dst[3], L->PresentId,
           (R->Kind == RKG_DISP_MPO_LOG_SET && L->Layer == 0u && (L->InFlags & 1u) == 0u)
               ? " (input flag only; the desktop window disposition is in the all planes off line)"
               : "");
  }
}

// 写出一条记录。PASSIVE 与 DISPATCH 直接写；DIRQL 记进环：先把槽的序号清 0（读侧据此认出"正在写"），拷进内容，
// 最后写序号。写在中断同步里（一次一个）；万一两处同时写，序号取自 InterlockedIncrement，各写各的槽。
static VOID
RkgDispMpoFlipLogPut (PRKG_DISP Disp, const RKG_DISP_MPO_LOG_REC *Rec)
{
  RKG_DISP_MPO_LOG_REC *Slot;
  LONG                  Seq;

  if (KeGetCurrentIrql() <= DISPATCH_LEVEL) {
    RkgDispMpoFlipLogWrite(Rec);
    return;
  }
  Seq = InterlockedIncrement(&Disp->PlaneDiag.MpoLogSeq);
  Slot = &Disp->PlaneDiag.MpoLog[(ULONG)(Seq - 1) % RKG_DISP_MPO_LOG_RING];
  InterlockedExchange(&Slot->Seq, 0);
  RtlCopyMemory((PUCHAR)Slot + FIELD_OFFSET(RKG_DISP_MPO_LOG_REC, Kind), (const UCHAR *)Rec + FIELD_OFFSET(RKG_DISP_MPO_LOG_REC, Kind),
                sizeof(*Rec) - FIELD_OFFSET(RKG_DISP_MPO_LOG_REC, Kind));
  InterlockedExchange(&Slot->Seq, Seq);
}

// 层 0 的几何行（dispout_flip.c 的翻页写点在几何变化的那几笔调）：每口前 RKG_DISP_MPO_DESK_GEOM_LOG_FIRST 次
// 写出，之后只计数。任意 IRQL：DIRQL 记进日志环，由 DPC 写出（RkgDispMpoFlipLogDrain）。
static volatile LONG mDeskGeomLogCount[RKG_DISP_PORT_COUNT];

_Use_decl_annotations_
VOID
RkgDispMpoDeskGeomNote (PRKG_DISP Disp, ULONG Source, ULONG Port, PCSTR Text)
{
  RKG_DISP_MPO_LOG_REC Rec;
  LONG                 Nth;

  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT || Text == NULL) {
    return;
  }
  Nth = InterlockedIncrement(&mDeskGeomLogCount[Port]);
  if (Nth > RKG_DISP_MPO_DESK_GEOM_LOG_FIRST) {
    return;                                       // 限次：之后只计数
  }
  RtlZeroMemory(&Rec, sizeof(Rec));
  Rec.Kind = RKG_DISP_MPO_LOG_DESK_GEOM;
  Rec.Version = 3u;
  Rec.Source = Source;
  Rec.Port = Port;
  (VOID)RtlStringCbCopyNA(Rec.Why, sizeof(Rec.Why), Text, sizeof(Rec.Why) - 1);
  RkgDispMpoFlipLogPut(Disp, &Rec);
}

// 不受每帧补充行上限约束的边沿补充行（Esmart 开窗与关窗、YUV 格式或矩阵变化、全部平面关闭的首条处置行）。
// 任意 IRQL：DIRQL 记进日志环，由 DPC 写出。
static VOID
RkgDispMpoEdgeNote (PRKG_DISP Disp, ULONG Version, ULONG Source, ULONG Port, PCSTR Text)
{
  RKG_DISP_MPO_LOG_REC Rec;

  if (Disp == NULL || Text == NULL) {
    return;
  }
  RtlZeroMemory(&Rec, sizeof(Rec));
  Rec.Kind = RKG_DISP_MPO_LOG_NOTE;
  Rec.Version = Version;
  Rec.Source = Source;
  Rec.Port = Port;
  (VOID)RtlStringCbCopyNA(Rec.Why, sizeof(Rec.Why), Text, sizeof(Rec.Why) - 1);
  RkgDispMpoFlipLogPut(Disp, &Rec);
}

// 本源当前这一笔提交对应的生效序号（写组 tag，与 RkgDispMpoPendSync / RkgDispMpoPublish 同算式）。
static ULONG
RkgDispMpoCommitSeqOf (PRKG_DISP Disp, ULONG Source)
{
  LONG Tag;

  if (Disp == NULL || Source >= RKG_DISP_SRC_COUNT) {
    return 0u;
  }
  Tag = InterlockedCompareExchange(&Disp->Plane.MpoFlipTag[Source], 0, 0);
  if (Tag == 0) {
    Tag = InterlockedCompareExchange(&Disp->Plane.MpoCommitSeq[Source], 0, 0) + 1;
    if (Tag == 0) {
      Tag = 1;
    }
  }
  return (ULONG)Tag;
}

// 第 3 版翻页的补充行（层换窗口、关掉不再用的窗口、YUV 平面）：每口前 RKG_DISP_MPO_NOTE_LOG_FIRST 行写出，之后只
// 计数。任意 IRQL：DIRQL 记进日志环，由 DPC 写出。
static VOID
RkgDispMpoFlipNote (PRKG_DISP Disp, ULONG Source, ULONG Port, PCSTR Text)
{
  RKG_DISP_MPO_LOG_REC Rec;
  LONG                 Nth;

  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT || Text == NULL) {
    return;
  }
  Nth = InterlockedIncrement(&RkgDispMpoNoteSeen[Port]);
  if (Nth > RKG_DISP_MPO_NOTE_LOG_FIRST) {
    return;                                       // 限次：之后只计数
  }
  RtlZeroMemory(&Rec, sizeof(Rec));
  Rec.Kind = RKG_DISP_MPO_LOG_NOTE;
  Rec.Version = 3u;
  Rec.Source = Source;
  Rec.Port = Port;
  (VOID)RtlStringCbCopyNA(Rec.Why, sizeof(Rec.Why), Text, sizeof(Rec.Why) - 1);
  RkgDispMpoFlipLogPut(Disp, &Rec);
}

_Use_decl_annotations_
VOID
RkgDispMpoFlipLogDrain (PRKG_DISP Disp)
{  RKG_DISP_MPO_LOG_REC  Copy;
  RKG_DISP_MPO_LOG_REC *Slot;
  LONG                  Write;
  LONG                  Read;
  LONG                  Next;
  LONG                  S1;
  LONG                  S2;
  LONG                  Lost = 0;

  if (Disp == NULL) {
    return;
  }
  Write = InterlockedCompareExchange(&Disp->PlaneDiag.MpoLogSeq, 0, 0);
  for (;;) {
    Read = InterlockedCompareExchange(&Disp->PlaneDiag.MpoLogRead, 0, 0);
    if (Read >= Write) {
      break;
    }
    // 落后超过一圈时，更早的那些已经被盖掉：从环里还在的最早一条取起
    Next = (Write - Read > (LONG)RKG_DISP_MPO_LOG_RING) ? (Write - (LONG)RKG_DISP_MPO_LOG_RING + 1) : (Read + 1);
    Slot = &Disp->PlaneDiag.MpoLog[(ULONG)(Next - 1) % RKG_DISP_MPO_LOG_RING];
    S1 = InterlockedCompareExchange(&Slot->Seq, 0, 0);
    if (S1 == 0) {
      break;                                   // 写侧还在写这一槽：下一次 DPC 再取
    }
    RtlCopyMemory(&Copy, Slot, sizeof(Copy));
    S2 = InterlockedCompareExchange(&Slot->Seq, 0, 0);
    if (InterlockedCompareExchange(&Disp->PlaneDiag.MpoLogRead, Next, Read) != Read) {
      continue;                                // 另一个 DPC 先取走了
    }
    Lost += Next - Read - 1;
    if (S1 != Next || S2 != Next) {
      Lost++;                                  // 拷的时候被更新的记录盖掉了
      continue;
    }
    RkgDispMpoFlipLogWrite(&Copy);
  }
  if (Lost != 0) {
    GpuLog('W', "disp.mpo: flip log: %ld record(s) were overwritten before the DPC wrote them (%ld so far)", Lost,
           InterlockedAdd(&Disp->PlaneDiag.MpoLogLost, Lost));
  }
}

// ---- 被拒的多平面翻转仍然报完成 ----------------------------------------------------------------
// 多平面那两路的翻页项带多平面标志，系统按图层位图逐层比 PresentId（docs/display/mpo/plane-vsync/design.md）。
// 一次调用被拒时一笔寄存器都不写，但这次翻页仍在队列里等完成，所以要把读得到的每一层编号直接记成已生效：开着的
// 层 0 进 Src[].ScanPresentId（跟地址一起，见 RkgDispFlipRefuseMark），叠加层与关着的层 0 经 RkgDispMpoScanPut 合进
// 已生效的一笔，叠加层的地址记 0（这一层没写，没有可报的地址；带 PresentId 的通知只比编号）。开着的层照旧显示上一张
// 内容，关掉的层窗口也还开着——这一笔什么都没写，下一帧翻页会重新写或关。DDI 入口不再记收下的编号
// （RkgDispMpoCallRecord）与集合变化行：各层的编号已经在这里记好，DPC 下一张通知就报。
//
// 拒绝行一律经日志环：设扫描地址在中断同步里进来（DIRQL），GpuLog 在那里丢弃，所以计数与行都先记下来、
// 由 DPC 写出（RkgDispMpoFlipLogDrain）。翻页本体拒绝时由 RkgDispMpoFlipRefuseNote 写这一行，本体的计数
// （FlipReject）与本版本的计数（MpoReject / Mpo3Reject、MpoFlipRejects）都照旧加。

// 这一次调用读得到的平面表（机器无关的一份）：第 3 版按平面表逐项，第 1 版只有一项（层 0、没有编号）。
static VOID
RkgDispMpoRefuseTable (const RKG_DISP_MPO_CALL *Call, RKG_DISP_MPO_REFUSE_TABLE *Table)
{
  const DXGK_MULTIPLANE_OVERLAY_PLANE3 *P;
  const DXGK_PRIMARYCONTEXTDATA        *Ctx;
  ULONG                                 i;

  if (Table == NULL) {
    return;
  }
  Table->Count = 0u;
  if (Call == NULL) {
    return;
  }
  if (Call->Version != 3u || Call->ppPlanes == NULL) {
    // 第 1 版（或没有平面表）：层 0 的段与地址在入口读平面 0 时填进 Call。
    Table->Count = 1u;
    Table->P[0].Layer = 0u;
    Table->P[0].InFlags = 1u;
    Table->P[0].PresentId = 0u;
    Table->P[0].Contexts = 1u;
    Table->P[0].Segment = Call->DeskSegment;
    Table->P[0].Addr = Call->DeskAddr;
    return;
  }
  for (i = 0; i < Call->PlaneCount && i < RKG_DISP_MPO_MAX_PLANES; i++) {
    P = Call->ppPlanes[i];
    if (P == NULL) {
      continue;
    }
    Table->P[Table->Count].Layer = (uint32_t)P->LayerIndex;
    Table->P[Table->Count].InFlags = (uint32_t)P->InputFlags.Value;
    Table->P[Table->Count].PresentId = P->PresentId;
    Table->P[Table->Count].Contexts = (uint32_t)P->ContextCount;
    if (P->ContextCount >= 1u && P->ppContextData != NULL && P->ppContextData[0] != NULL) {
      Ctx = P->ppContextData[0];
      Table->P[Table->Count].Segment = (uint32_t)Ctx->SegmentId;
      Table->P[Table->Count].Addr = (ULONG64)Ctx->SegmentAddress.QuadPart;
    }
    Table->Count++;
  }
}

// 这次调用读不出平面表时不能记完成：平面表为空、平面指针为空、平面数超过数组，或源号越界（没有源记录）。
// 这些输入按 WDK 由系统与用户态保证，出现就说明它们是缺陷；拒绝行照写，返回码保留 STATUS_INVALID_PARAMETER。
// 判据在纯函数 RkgDispCalcMpoCallReadable 里（主机单测逐条核对）。
static uint32_t
RkgDispMpoCallReadable (const RKG_DISP_MPO_CALL *Call)
{
  uint32_t FirstNull = 0xFFFFFFFFu;
  ULONG    i;

  if (Call == NULL) {
    return 0;
  }
  for (i = 0; Call->Version == 3u && Call->ppPlanes != NULL && i < Call->PlaneCount &&
              i < RKG_DISP_MPO_MAX_PLANES; i++) {
    if (Call->ppPlanes[i] == NULL) {
      FirstNull = (uint32_t)i;
      break;
    }
  }
  return RkgDispCalcMpoCallReadable(Call->Version, Call->PlaneCount, (Call->ppPlanes == NULL) ? 1u : 0u, FirstNull,
                                    Call->Source);
}

_Use_decl_annotations_
uint32_t
RkgDispMpoFlipRefusePages (PRKG_DISP Disp, RKG_DISP_MPO_CALL *Call, BOOLEAN KeepWritten)
{
  RKG_DISP_MPO_REFUSE_TABLE T;
  RKG_DISP_MPO_SET          Set;
  ULONG                     i;
  ULONG                     Written;

  if (Disp == NULL || Call == NULL || Call->Source >= RKG_DISP_SRC_COUNT) {
    return 0;
  }
  RtlZeroMemory(&T, sizeof(T));
  RtlZeroMemory(&Set, sizeof(Set));
  RkgDispMpoRefuseTable(Call, &T);
  // 平面表里的每个叠加层（开着的与关掉的）与关着的层 0 记进同一笔，直接合进已生效的一笔：这一笔一个寄存器都没写，
  // 不等帧起点。开着的叠加层没有写进窗口，地址记 0。开着的层 0 由 RkgDispFlipRefuseMark 按它的地址记。没提的层不动。
  // KeepWritten 时已写进影子寄存器的层（在待生效的一笔里）照旧等生效：提前记成已生效会让系统释放硬件还在扫的上一块缓冲。
  Written = KeepWritten ? (ULONG)InterlockedCompareExchange(&Disp->Plane.MpoPendLayers[Call->Source], 0, 0) : 0u;
  for (i = 0; i < T.Count; i++) {
    if (T.P[i].Layer >= RKG_DISP_MPO_MAX_PLANES || (Written & (1u << T.P[i].Layer)) != 0u) {
      continue;
    }
    if (T.P[i].Layer == 0u && (T.P[i].InFlags & 1u) != 0u) {
      continue;
    }
    RkgDispCalcMpoSetPut(&Set, T.P[i].Layer, T.P[i].PresentId, 0u, ((T.P[i].InFlags & 1u) == 0u) ? 1u : 0u);
  }
  RkgDispMpoScanPut(Disp, Call->Source, &Set);
  Call->Refused = 1;
  return 1;
}

// 被拒或不等确认的一笔把层 0 记成已生效（RkgDispFlipRefuseMarkSync）用的中断同步上下文：Plan 是纯函数算好的记账，
// CommitSeq 是这一笔的提交号。只在本文件里经 RkgDispMpoRecSync 交给回调。
typedef struct _RKG_DISP_MPO_REFUSE_CTX {
  PRKG_DISP                   Disp;
  ULONG                       Source;
  LONG                        CommitSeq;
  const RKG_DISP_FLIP_REFUSE *Plan;
} RKG_DISP_MPO_REFUSE_CTX;

// 记账的内容由纯函数定（主机单测逐项核对），这里只把六项写回源记录：先清待确认，再写已扫。层 0 从待生效的一笔里
// 去掉（这一笔已直接记成已生效，帧起点的生效搬运不能再把旧编号搬回去）。
static BOOLEAN
RkgDispFlipRefuseMarkSync (_In_ PVOID Ctx)
{
  RKG_DISP_MPO_REFUSE_CTX *C = (RKG_DISP_MPO_REFUSE_CTX *)Ctx;
  RKG_DISP_FLIP_RECORD     Rec;
  PRKG_DISP_SOURCE         Src = &C->Disp->Src[C->Source];

  RtlZeroMemory(&Rec, sizeof(Rec));
  Rec.PendingPa = (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Src->PendingPa, 0, 0);
  Rec.PendingPresentId = (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Src->PendingPresentId, 0, 0);
  Rec.PendingSeq = InterlockedCompareExchange(&Src->PendingSeq, 0, 0);
  (VOID)RkgDispCalcFlipRefuseApply(C->Plan, C->CommitSeq, &Rec);
  InterlockedExchange(&Src->PendingSeq, Rec.PendingSeq);
  InterlockedExchange64((volatile LONG64 *)&Src->PendingPa, (LONG64)Rec.PendingPa);
  RkgDispMpoPendDrop(C->Disp, C->Source, 1u);
  InterlockedIncrement(&C->Disp->Plane.MpoScanGen[C->Source]);   // 已生效的一笔正在改（奇数），DPC 读到时重读
  InterlockedExchange64((volatile LONG64 *)&Src->ScanPa, (LONG64)Rec.ScanPa);
  InterlockedExchange64((volatile LONG64 *)&Src->ScanPresentId, (LONG64)Rec.ScanPresentId);
  InterlockedIncrement(&C->Disp->Plane.MpoScanGen[C->Source]);
  InterlockedExchange(&Src->ScanSeq, Rec.ScanSeq);
  InterlockedExchange(&Src->ScanRefused, (LONG)Rec.ScanRefused);
  return TRUE;
}

// 把纯函数算好的一笔记账写回源记录（不写寄存器）。返回 1 = 写好了。
uint32_t
RkgDispFlipRefuseMarkPlan (_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ const RKG_DISP_FLIP_REFUSE *Plan,
                           _In_ LONG CommitSeq)
{
  RKG_DISP_MPO_REFUSE_CTX C;

  if (Disp == NULL || Source >= RKG_DISP_SRC_COUNT || Plan == NULL) {
    return 0;                                    // 没有源记录可写：调用方保留原返回码
  }
  RtlZeroMemory(&C, sizeof(C));
  C.Disp = Disp;
  C.Source = Source;
  C.CommitSeq = CommitSeq;
  C.Plan = Plan;
  RkgDispMpoRecSync(Disp, RkgDispFlipRefuseMarkSync, &C);
  // 层 0 这一笔记成已扫、没有等帧起点：翻页日志记成已取消（编号非 0 才写）。降级、口关着、源不可见与拒绝都经这里。
  if (Plan->ScanPresentId != 0u) {
    ULONG64 Ids[RKG_HWFQ_LAYERS];

    RtlZeroMemory(Ids, sizeof(Ids));
    Ids[0] = Plan->ScanPresentId;
    RkgDispHwfqRetire(Disp, Source, 1u, Ids, FALSE);
  }
  return 1;
}

// 多平面入口用：按地址/编号算记账（RkgDispCalcFlipRefuse）再写回。地址与编号、要不要强制上报、这次由谁报，
// 全由纯函数定；这里只读源记录里的目标位图与就绪口。
uint32_t
RkgDispFlipRefuseMark (_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ uint64_t Addr, _In_ uint64_t Pa,
                       _In_ uint64_t PresentId, _In_ LONG CommitSeq, _Out_opt_ RKG_DISP_FLIP_REFUSE *Plan)
{
  RKG_DISP_FLIP_REFUSE_IN In;
  RKG_DISP_FLIP_REFUSE    Out;

  if (Disp == NULL || Source >= RKG_DISP_SRC_COUNT) {
    return 0;                                    // 没有源记录可写：调用方保留原返回码
  }
  In.Addr = Addr;
  In.Pa = Pa;
  In.PresentId = PresentId;
  In.Targets = Disp->Src[Source].TargetMask;
  In.ReadyMask = RkgDispReadyMask(Disp);
  if (RkgDispCalcFlipRefuse(&In, &Out) == 0) {
    return 0;
  }
  if (RkgDispFlipRefuseMarkPlan(Disp, Source, &Out, CommitSeq) == 0) {
    return 0;
  }
  if (Plan != NULL) {
    *Plan = Out;
  }
  return 1;
}

_Use_decl_annotations_
uint32_t
RkgDispMpoFlipRefuseMark (PRKG_DISP Disp, RKG_DISP_MPO_CALL *Call, uint32_t *Report)
{
  RKG_DISP_MPO_REFUSE_TABLE T;
  RKG_DISP_FLIP_REFUSE      Plan;
  uint64_t                  Id[RKG_DISP_MPO_MAX_PLANES];
  uint64_t                  Addr = 0;
  uint64_t                  Pa = 0;
  uint64_t                  PresentId = 0;
  uint32_t                  Segment = 0;
  uint32_t                  Form = RKG_SEG_FORM_NONE;
  LONG                      CommitSeq;

  if (Disp == NULL || Call == NULL) {
    return 0;
  }
  if (Report != NULL) {
    *Report = RKG_DISP_FLIP_REFUSE_NONE;
  }
  if (RkgDispMpoCallReadable(Call) == 0 || Call->Source >= RKG_DISP_SRC_COUNT) {
    return 0;
  }
  // 开着的层 0 的段地址与编号（层 0 在表里的次序不限）：拒绝时按它们把这次翻页记成已扫。
  RtlZeroMemory(&T, sizeof(T));
  RkgDispMpoRefuseTable(Call, &T);
  RkgDispCalcMpoRefusePlan(&T, Id, &Segment, &Addr, &PresentId);
  if (Segment == RKG_SEG_APERTURE) {
    // 就绪时层 0 的段地址就是光圈的 IOVA，记成已扫的值与写进硬件的一致。
    Pa = Addr;
    Form = RKG_SEG_FORM_BASE;
  }
  CommitSeq = InterlockedCompareExchange(&Disp->Src[Call->Source].CommitSeq, 0, 0);
  if (PresentId != 0u || Addr != 0u) {
    // 这一笔带层 0：记它的地址与编号。只换叠加层的调用（层 0 没提）不动层 0 的已扫记录——层 0 的那一路
    // 靠它报类型 10，清掉它叠加层的编号就报不出去。
    if (RkgDispFlipRefuseMark(Disp, Call->Source, Addr, Pa, PresentId, CommitSeq, &Plan) == 0) {
      return 0;
    }
    if (Report != NULL) {
      *Report = Plan.Report;
    }
  } else {
    uint32_t Targets = Disp->Src[Call->Source].TargetMask;
    uint32_t Ready = RkgDispReadyMask(Disp);

    if (Report != NULL) {
      *Report = (Targets == 0u) ? RKG_DISP_FLIP_REFUSE_NONE
                                : (((Targets & Ready) != 0u) ? RKG_DISP_FLIP_REFUSE_NOW : RKG_DISP_FLIP_REFUSE_WAIT);
    }
  }
  (VOID)RkgDispMpoFlipRefusePages(Disp, Call, FALSE);
  return 1;
}

// 一条拒绝行：计数（本版本的、按（源，原因）的、0xE03 的"最近一次拒绝"）与行本身都先记下，PASSIVE 与
// DISPATCH 直接写出、DIRQL 进日志环由 DPC 写。Tail 是行尾的完成说明（已拼好），Status 是回给系统的值。
// 两个入口（本体的拒绝与入口自己的拒绝）共用这一处，行格式与限频口径只有一份。
static NTSTATUS
RkgDispMpoFlipNoteWrite (PRKG_DISP Disp, RKG_DISP_MPO_CALL *Call, ULONG Port, ULONG Plane, ULONG Layer,
                         uint32_t Reason, uint32_t Field, int32_t Value, PCSTR Why, PCSTR Tail, NTSTATUS Status)
{
  RKG_DISP_MPO_LOG_REC Rec;
  ULONG                Source;
  ULONG                Src;
  LONG                 Nth;

  if (Disp == NULL || Call == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  Source = Call->Source;
  Src = (Source < RKG_DISP_SRC_COUNT) ? Source : 0;
  InterlockedIncrement((Call->Version == 1u) ? &Disp->PlaneDiag.MpoReject : &Disp->PlaneDiag.Mpo3Reject);
  // 留一份"最近一次拒绝"给 0xE03 末尾那一块（诊断用）。6 个 32 位量先写，源号最后写：PASSIVE 侧读到新源号才算
  // 这一笔完整，读到旧的就是上一次拒绝。原因名定长拷贝，不分配。
  InterlockedExchange(&Disp->PlaneDiag.MpoLastRejPlane, (LONG)Plane);
  InterlockedExchange(&Disp->PlaneDiag.MpoLastRejLayer, (LONG)Layer);
  InterlockedExchange(&Disp->PlaneDiag.MpoLastRejPort, (LONG)Port);
  InterlockedExchange(&Disp->PlaneDiag.MpoLastRejWhy, (LONG)Reason);
  InterlockedExchange(&Disp->PlaneDiag.MpoLastRejField, (LONG)Field);
  InterlockedExchange(&Disp->PlaneDiag.MpoLastRejValue, (LONG)Value);
  (VOID)RtlStringCbCopyNA(Disp->PlaneDiag.MpoLastRejText, sizeof(Disp->PlaneDiag.MpoLastRejText), RkgDispCalcMpoFlipName(Reason),
                          sizeof(Disp->PlaneDiag.MpoLastRejText) - 1);
  InterlockedExchange(&Disp->PlaneDiag.MpoLastRejSrc, (LONG)Src);
  InterlockedIncrement(&Disp->Plane.MpoFlipRejects[Src][RkgDispMpoFlipSlot(Reason, Field)]);
  Nth = InterlockedIncrement(&Disp->PlaneDiag.MpoFlipRejSeen[Src]);
  if (RkgDispCalcMpoFlipLogDue((uint32_t)Nth) == 0u) {
    return Status;                               // 限频：只计数
  }
  RtlZeroMemory(&Rec, sizeof(Rec));
  Rec.Kind = RKG_DISP_MPO_LOG_REJECT;
  Rec.Version = Call->Version;
  Rec.Source = Source;
  Rec.Nth = (ULONG)Nth;
  Rec.Mpo = Disp->Plane.Mpo;
  Rec.PlaneCount = Call->PlaneCount;
  Rec.Port = Port;
  Rec.Plane = Plane;
  Rec.Layer = Layer;
  Rec.Reason = Reason;
  Rec.Field = Field;
  Rec.Value = (LONG)Value;
  Rec.Status = Status;
  if (Why != NULL) {
    (VOID)RtlStringCbCopyNA(Rec.Why, sizeof(Rec.Why), Why, sizeof(Rec.Why) - 1);
  }
  if (Tail != NULL && Tail[0] != '\0') {
    if (Rec.Why[0] != '\0') {
      (VOID)RtlStringCbCatA(Rec.Why, sizeof(Rec.Why), "; ");
    }
    (VOID)RtlStringCbCatA(Rec.Why, sizeof(Rec.Why), Tail);
  }
  RkgDispMpoLogFillPlanes(Call, &Rec);
  RkgDispMpoFlipLogPut(Disp, &Rec);
  return Status;
}

// 两个设扫描地址 DDI 的入口自己的拒绝都经这里（口径见 dispout.h 的原型）：先记完成，再写拒绝行。
_Use_decl_annotations_
NTSTATUS
RkgDispMpoFlipRejectNote (PRKG_DISP Disp, RKG_DISP_MPO_CALL *Call, ULONG Port, ULONG Plane, ULONG Layer,
                          uint32_t Reason, uint32_t Field, int32_t Value, PCSTR Why)
{
  CHAR     Tail[192];
  uint32_t Refused = 0;
  uint32_t Report = RKG_DISP_FLIP_REFUSE_NONE;

  if (Disp == NULL || Call == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  // 平面表读得出来（源号在范围内）时把各层编号记成已扫、置 Call->Refused，这次调用返回 STATUS_SUCCESS；
  // 读不出来时保留 STATUS_INVALID_PARAMETER，并把原因写进拒绝行。
  if (RkgDispMpoFlipRefuseMark(Disp, Call, &Report) != 0) {
    Refused = 1;
  }
  if (Refused != 0) {
    (VOID)RtlStringCbPrintfA(Tail, sizeof(Tail), "no register written, recorded as scanned, %s",
                             RkgDispCalcFlipRefuseName(Report));
  } else {
    (VOID)RtlStringCbCopyA(Tail, sizeof(Tail), "the plane table cannot be read, so this flip is not reported and the "
                             "system retries it");
  }
  return RkgDispMpoFlipNoteWrite(Disp, Call, Port, Plane, Layer, Reason, Field, Value, Why, Tail,
                                 Refused ? STATUS_SUCCESS : STATUS_INVALID_PARAMETER);
}

// 翻页本体拒绝之后的那一条拒绝行（本体已经记好完成：RkgDispFlipRefuseMark 与 RkgDispMpoFlipRefusePages）。
// Wrote 是本体的写入情况（"no register written" 或"哪些笔已经进硬件"），由本体按分支给；Reason 沿用改动前的
// "口接不下这次翻转"、value 沿用本体原先回给系统的 0xc000000d，便于与旧日志对比；status 是这次的返回码。
_Use_decl_annotations_
NTSTATUS
RkgDispMpoFlipRefuseNote (PRKG_DISP Disp, RKG_DISP_MPO_CALL *Call, ULONG Port, ULONG Plane, ULONG Layer,
                          PCSTR Why, PCSTR Wrote, uint32_t Report)
{
  CHAR Tail[224];

  if (Disp == NULL || Call == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  (VOID)RtlStringCbPrintfA(Tail, sizeof(Tail), "%s, recorded as scanned, %s",
                           (Wrote != NULL) ? Wrote : "no register written", RkgDispCalcFlipRefuseName(Report));
  return RkgDispMpoFlipNoteWrite(Disp, Call, Port, Plane, Layer, RKG_DISP_MPO_FL_PORT, RKG_DISP_MPO_WF_NONE,
                                 (int32_t)STATUS_INVALID_PARAMETER, Why, Tail, STATUS_SUCCESS);
}

typedef struct _RKG_DISP_MPO_PATH_LOG_LAST {
  uint32_t Valid;
  uint32_t Port;
  uint32_t DspSt;
  uint32_t DspInfo;
  uint32_t SclFactor;
} RKG_DISP_MPO_PATH_LOG_LAST;

static RKG_DISP_MPO_PATH_LOG_LAST mMpoPathLogLast[RKG_DISP_SRC_COUNT][RKG_DISP_MPO_FLIP_OVERLAYS];

// 路径映射或 ClipRect 真正改变时，写实际进入本口窗口寄存器的目标矩形与两轴因子。
// 平常 1:1 路径 OvPath 为 0，不增加日志；同一源、层、口的同一几何只写第一次。
static VOID
RkgDispMpoPathNote (PRKG_DISP Disp, const RKG_DISP_MPO_CALL *Call, const RKG_DISP_MPO_FLIP *Flip, ULONG Slot)
{
  RKG_DISP_MPO_PATH_LOG_LAST *Last;
  RKG_DISP_MPO_LOG_REC        Rec;
  uint32_t                    DspSt;
  uint32_t                    DspInfo;
  uint32_t                    SclFactor;
  ULONG                       Left;
  ULONG                       Top;
  ULONG                       Right;
  ULONG                       Bottom;

  Last = &mMpoPathLogLast[Call->Source][Slot];
  if (Flip->OvPresent[Slot] == 0u) {
    if (Flip->OvClose[Slot] != 0u) {
      Last->Valid = 0u;                          // 这次明确关窗；仅没提这一层时保留上一份几何
    }
    return;
  }
  if ((Flip->OvPath & (1u << Slot)) == 0u) {
    Last->Valid = 0u;
    return;
  }
  if (Flip->OvIsCl[Slot] == 0u) {
    DspSt = Flip->OvPlan[Slot].E.DspSt;
    DspInfo = Flip->OvPlan[Slot].E.DspInfo;
    SclFactor = Flip->OvPlan[Slot].E.SclFactor;
  } else if (Flip->OvAfbc[Slot] != 0u) {
    DspSt = Flip->OvPlan[Slot].A.DspSt;
    DspInfo = Flip->OvPlan[Slot].A.DspInfo;
    SclFactor = Flip->OvPlan[Slot].A.SclFactor;
  } else {
    DspSt = Flip->OvPlan[Slot].C.DspSt;
    DspInfo = Flip->OvPlan[Slot].C.DspInfo;
    SclFactor = Flip->OvPlan[Slot].C.SclFactor;
  }
  if (Last->Valid != 0u && Last->Port == Flip->Port && Last->DspSt == DspSt && Last->DspInfo == DspInfo &&
      Last->SclFactor == SclFactor) {
    return;
  }
  Last->Valid = 1u;
  Last->Port = Flip->Port;
  Last->DspSt = DspSt;
  Last->DspInfo = DspInfo;
  Last->SclFactor = SclFactor;
  Left = DspSt & 0xFFFFu;
  Top = (DspSt >> 16) & 0xFFFFu;
  Right = Left + (DspInfo & 0xFFFFu) + 1u;
  Bottom = Top + ((DspInfo >> 16) & 0xFFFFu) + 1u;
  RtlZeroMemory(&Rec, sizeof(Rec));
  Rec.Kind = RKG_DISP_MPO_LOG_DESK_GEOM;
  Rec.Version = Call->Version;
  Rec.Source = Call->Source;
  Rec.Port = Flip->Port;
  (VOID)RtlStringCbPrintfA(Rec.Why, sizeof(Rec.Why), "plane %lu -> port %lu dst %lu,%lu,%lu,%lu "
                           "(scale 0x%04lx 0x%04lx)", (ULONG)(Slot + 1u), (ULONG)Flip->Port, Left, Top, Right,
                           Bottom, (ULONG)(SclFactor & 0xFFFFu), (ULONG)((SclFactor >> 16) & 0xFFFFu));
  RkgDispMpoFlipLogPut(Disp, &Rec);
}

_Use_decl_annotations_
VOID
RkgDispMpoFlipPassNote (PRKG_DISP Disp, const RKG_DISP_MPO_CALL *Call, const RKG_DISP_MPO_FLIP *Flip)
{
  RKG_DISP_MPO_LOG_REC Rec;
  ULONG                Src;
  ULONG                i;
  LONG                 Nth;
  uint32_t             Due;

  if (Disp == NULL || Call == NULL || Flip == NULL || Call->Source >= RKG_DISP_SRC_COUNT) {
    return;
  }
  Src = Call->Source;
  Nth = InterlockedIncrement(&Disp->PlaneDiag.MpoFlipPassSeen[Src]);
  Due = RkgDispCalcMpoFlipLogDue((uint32_t)Nth);
  if (Due != 0u) {
    RtlZeroMemory(&Rec, sizeof(Rec));
    Rec.Kind = RKG_DISP_MPO_LOG_PASS;
    Rec.Version = Call->Version;
    Rec.Source = Src;
    Rec.Nth = (ULONG)Nth;
    Rec.Mpo = Disp->Plane.Mpo;
    Rec.PlaneCount = Call->PlaneCount;
    Rec.Port = Flip->Port;
    Rec.Status = STATUS_SUCCESS;
    Rec.Close = (Flip->OvClose[0] != 0u ? 1u : 0u) | (Flip->OvClose[1] != 0u ? 2u : 0u);
    RkgDispMpoLogFillPlanes(Call, &Rec);
    // 选中的窗口：层 0 是本口的桌面窗口，层 1、层 2 取写清单。只有这一笔写了的层才有选中的窗口（OvPresent）；提了而关着的
    // 层 OvWin 是 0，而编号 0 是 CLUSTER0 的合法编号，所以没有窗口时写 RKG_DISP_MPO_LOG_WIN_NONE（日志按标签写 none），
    // 与池日志同一约定，不拿 0 顶替。
    for (i = 0; i < Rec.Logged; i++) {
      if (Rec.P[i].Layer == 0u) {
        Rec.P[i].Win = (Flip->Port < RKG_DISP_PORT_COUNT) ? Disp->Desk.DeskWin[Flip->Port] : 0u;
      } else if (Rec.P[i].Layer >= 1u && Rec.P[i].Layer <= RKG_DISP_MPO_FLIP_OVERLAYS) {
        Rec.P[i].Win = (Flip->OvPresent[Rec.P[i].Layer - 1u] != 0u) ? Flip->OvWin[Rec.P[i].Layer - 1u]
                                                                    : RKG_DISP_MPO_LOG_WIN_NONE;
      }
    }
    RkgDispMpoFlipLogPut(Disp, &Rec);
  }
  // 几何变化日志不受通过行限频：有限频的平面行之后写；没到通过行限频时也保留这一行实际写表结果。
  for (i = 0; i < RKG_DISP_MPO_FLIP_OVERLAYS; i++) {
    RkgDispMpoPathNote(Disp, Call, Flip, i);
  }
}

_Use_decl_annotations_
uint32_t
RkgDispMpoRawKindOf (const RKG_DISP_MPO_CALL *Call)
{
  const DXGK_MULTIPLANE_OVERLAY_PLANE3 *P;
  RKG_DISP_MPO_RAW_PLANE                Pl[RKG_DISP_MPO_MAX_PLANES];
  uint32_t                              N = 0;
  ULONG                                 i;

  if (Call == NULL || Call->ppPlanes == NULL) {
    return RkgDispCalcMpoRawKind(NULL, 0u);
  }
  for (i = 0; i < Call->PlaneCount && i < RKG_DISP_MPO_MAX_PLANES; i++) {
    P = Call->ppPlanes[i];
    Pl[N].Enabled = (P != NULL && P->InputFlags.Enabled != 0) ? 1u : 0u;
    Pl[N].PresentId = (P != NULL) ? (uint64_t)P->PresentId : 0u;
    N++;
  }
  return RkgDispCalcMpoRawKind(Pl, N);
}

// 第 3 版翻页带的合成后参数：每源最近一次的取值与已写的变化行数（RkgDispCalcMpoFlipPostDue）。按本次加载记，
// 与核对一侧的 mPostCompRawLast 同一口径。同一个源的翻页由系统串行发来，按源分开的两项不加锁。
static RKG_DISP_MPO_POSTCOMP_IN mFlipPostLast[RKG_DISP_SRC_COUNT];
static LONG                     mFlipPostLines[RKG_DISP_SRC_COUNT];

_Use_decl_annotations_
VOID
RkgDispMpoRawNote (PRKG_DISP Disp, PGPU_DEVICE Dev, const DXGKARG_SETVIDPNSOURCEADDRESSWITHMULTIPLANEOVERLAY3 *Arg)
{
  RKG_DISP_MPO_LOG_REC                             Rec;
  RKG_DISP_MPO_CALL                                Call;
  RKG_DISP_MPO_POSTCOMP_IN                         Now;
  const DXGK_MULTIPLANE_OVERLAY_POST_COMPOSITION *Post;
  uint32_t                                         Kind;
  uint32_t                                         RawDue;
  ULONG                                            PostLine = 0;
  LONG                                             Nth;
  LONG                                             OffNth = 0;

  if (Disp == NULL || Arg == NULL) {
    return;
  }
  // 合成后参数与本源上一次不同：另记一条，不受下面的限次影响
  Post = Arg->pPostComposition;
  RtlZeroMemory(&Now, sizeof(Now));
  if (Post != NULL) {
    Now.Flags = (uint32_t)Post->Flags.Value;
    Now.SrcLeft = (int32_t)Post->SrcRect.left;
    Now.SrcTop = (int32_t)Post->SrcRect.top;
    Now.SrcRight = (int32_t)Post->SrcRect.right;
    Now.SrcBottom = (int32_t)Post->SrcRect.bottom;
    Now.DstLeft = (int32_t)Post->DstRect.left;
    Now.DstTop = (int32_t)Post->DstRect.top;
    Now.DstRight = (int32_t)Post->DstRect.right;
    Now.DstBottom = (int32_t)Post->DstRect.bottom;
    Now.Rotation = (uint32_t)Post->Rotation;
  }
  if (Arg->VidPnSourceId < RKG_DISP_SRC_COUNT &&
      RkgDispCalcMpoFlipPostDue(&mFlipPostLast[Arg->VidPnSourceId], &Now,
                                (uint32_t)mFlipPostLines[Arg->VidPnSourceId]) != 0u) {
    mFlipPostLast[Arg->VidPnSourceId] = Now;
    PostLine = (ULONG)InterlockedIncrement(&mFlipPostLines[Arg->VidPnSourceId]);
  }
  RtlZeroMemory(&Call, sizeof(Call));
  Call.Dev = Dev;
  Call.Version = 3u;
  Call.Source = Arg->VidPnSourceId;
  Call.PlaneCount = Arg->PlaneCount;
  Call.ppPlanes = (const DXGK_MULTIPLANE_OVERLAY_PLANE3 *const *)Arg->ppPlanes;
  Kind = RkgDispMpoRawKindOf(&Call);
  Nth = InterlockedIncrement(&Disp->PlaneDiag.MpoRawSeen);
  if (Kind != RKG_DISP_MPO_RAW_KIND_PRESENT) {
    OffNth = InterlockedIncrement(&Disp->PlaneDiag.MpoRawOffSeen);
  }
  RawDue = RkgDispCalcMpoRawDue((uint32_t)Nth, (uint32_t)OffNth);
  if (RawDue == 0u && PostLine == 0u) {
    return;
  }
  RtlZeroMemory(&Rec, sizeof(Rec));
  Rec.Kind = RKG_DISP_MPO_LOG_RAW;
  Rec.Version = 3u;
  Rec.Source = Call.Source;
  Rec.Nth = (ULONG)Nth;
  Rec.Mpo = Disp->Plane.Mpo;
  Rec.PlaneCount = Call.PlaneCount;
  Rec.Port = RKG_DISP_PORT_COUNT;
  Rec.RawKind = Kind;
  Rec.RawIrql = (ULONG)KeGetCurrentIrql();
  Rec.RawInFlags = (ULONG)Arg->InputFlags.Value;
  Rec.RawOutFlags = (ULONG)Arg->OutputFlags.Value;
  Rec.RawDuration = (ULONG)Arg->Duration;
  Rec.RawHdr = (ULONG64)(ULONG_PTR)Arg->pHDRMetaData;
  Rec.RawTarget = (ULONG64)Arg->TargetFlipTime;
  Rec.RawPostLine = PostLine;
  Rec.RawPost = (ULONG64)(ULONG_PTR)Post;
  if (Post != NULL) {
    Rec.RawPostFlags = (ULONG)Post->Flags.Value;
    Rec.RawPostSrc[0] = (LONG)Post->SrcRect.left;
    Rec.RawPostSrc[1] = (LONG)Post->SrcRect.top;
    Rec.RawPostSrc[2] = (LONG)Post->SrcRect.right;
    Rec.RawPostSrc[3] = (LONG)Post->SrcRect.bottom;
    Rec.RawPostDst[0] = (LONG)Post->DstRect.left;
    Rec.RawPostDst[1] = (LONG)Post->DstRect.top;
    Rec.RawPostDst[2] = (LONG)Post->DstRect.right;
    Rec.RawPostDst[3] = (LONG)Post->DstRect.bottom;
    Rec.RawPostRot = (ULONG)Post->Rotation;
  }
  RkgDispMpoLogFillPlanes(&Call, &Rec);
  RkgDispMpoFlipLogPut(Disp, &Rec);
}

_Use_decl_annotations_
VOID
RkgDispMpoSetNote (PRKG_DISP Disp, const RKG_DISP_MPO_CALL *Call, ULONG Port, ULONG Old, ULONG New, NTSTATUS Status)
{
  RKG_DISP_MPO_LOG_REC Rec;
  ULONG                Src;
  ULONG                i;
  ULONG                Layer;

  if (Disp == NULL || Call == NULL || Call->Source >= RKG_DISP_SRC_COUNT) {
    return;
  }
  Src = Call->Source;
  RtlZeroMemory(&Rec, sizeof(Rec));
  Rec.Kind = RKG_DISP_MPO_LOG_SET;
  Rec.Version = Call->Version;
  Rec.Source = Src;
  Rec.Nth = (ULONG)InterlockedIncrement(&Disp->PlaneDiag.MpoSetSeen[Src]);
  Rec.Mpo = Disp->Plane.Mpo;
  Rec.PlaneCount = Call->PlaneCount;
  Rec.Port = Port;
  Rec.Status = Status;
  Rec.SetOld = Old;
  Rec.SetNew = New;
  // 这次调用刚把关掉的层记进待生效的一笔：读到的就是这一笔给关掉的层带的编号
  for (i = 0; i < 2u; i++) {
    Rec.CloseId[i] = (((ULONG)InterlockedCompareExchange(&Disp->Plane.MpoPendClosed[Src], 0, 0) & (2u << i)) != 0u)
                         ? (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Disp->Plane.MpoPendId[Src][i + 1u], 0, 0)
                         : 0u;
  }
  RkgDispMpoLogFillPlanes(Call, &Rec);
  // 窗口：层 0 是本口的桌面窗口，叠加层取这一层最近一次翻页或关窗写下的窗口
  for (i = 0; i < Rec.Logged; i++) {
    Layer = Rec.P[i].Layer;
    if (Layer == 0u) {
      Rec.P[i].Win = (Port < RKG_DISP_PORT_COUNT) ? Disp->Desk.DeskWin[Port] : 0u;
    } else if (Layer < 3u) {
      // 这一层有没有记录看 MpoFlipWinOn 的位：0 是 CLUSTER0 的合法编号，没有记录时写 RKG_DISP_MPO_LOG_WIN_NONE
      // （日志按标签写 none），不拿 0 顶替
      Rec.P[i].Win = ((InterlockedCompareExchange(&Disp->Plane.MpoFlipWinOn[Src], 0, 0) & (1L << Layer)) != 0)
                         ? (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->Plane.MpoFlipWin[Src][Layer], 0, 0)
                         : RKG_DISP_MPO_LOG_WIN_NONE;
    }
  }
  RkgDispMpoFlipLogPut(Disp, &Rec);
}

// 写清单那一节的拒绝：对象（平面序号、层号）取自清单，交给 RkgDispMpoFlipRejectNote。
static VOID
RkgDispMpoFlipReject (PRKG_DISP Disp, RKG_DISP_MPO_CALL *Call, ULONG Port, const RKG_DISP_MPO_FLIP *Table,
                      uint32_t Reason, uint32_t Field, int32_t Value, PCSTR Why)
{
  if (Table == NULL) {
    return;
  }
  (VOID)RkgDispMpoFlipRejectNote(Disp, Call, Port, (ULONG)Table->Plane, (ULONG)Table->Layer, Reason, Field, Value, Why);
}

_Use_decl_annotations_
BOOLEAN
RkgDispMpoFlipPrepare (PRKG_DISP Disp, RKG_DISP_MPO_CALL *Call, const RKG_DISP_MPO_LAYER_SET *Set,
                       ULONG64 DeskPa, RKG_DISP_MPO_FLIP *Out)
{
  const DXGK_MULTIPLANE_OVERLAY_PLANE3 *P;
  const DXGK_PRIMARYCONTEXTDATA        *Ctx;
  PGPU_DEVICE                          Dev;
  RKG_DISP_MPO_FLIP_IN                 In;
  RKG_DISP_MPO_PLANE_IN                Pl[RKG_DISP_MPO_FLIP_OVERLAYS];
  RKG_DISP_MPO_PLANE_IN                Mapped;
  RKG_DISP_MPO_ASSIGN_IN               AsgIn;
  RKG_DISP_MPO_ASSIGN                  Asg;
  RKG_DISP_MPO_YUV_FMT                 YuvFmt;
  RKG_DISP_MPO_YUV_CSC_IN              CscIn;
  RKG_DISP_MPO_YUV_CSC                 CscOut;
  RKG_DISP_MPO_WIN_IN                 *WinIn;
  RKG_DISP_MPO_POOL                    Pool;
  RKG_DISP_MPO_LIMITS                  Limits;
  RKG_DISP_WIN_GEOM                    DeskGeom;
  const RKG_DISP_WIN_GEOM             *PathGeom;
  RKG_DISP_FLIP_ALLOC                  Alloc;
  RKG_DISP_SOURCE                     *SrcRec;
  RKG_DISP_AP_CHK                      Ap;                  // 就绪时的平面地址核对入参
  RKG_VOPMMU_PLAN                      ApPlan;              // 光圈的 IOVA 规划（建表之后只读）
  NTSTATUS                             AllocSt;
  ULONG64                              Pa[RKG_DISP_MPO_FLIP_OVERLAYS];
  ULONG64                              PendId[RKG_DISP_MPO_FLIP_OVERLAYS];
  ULONG64                              Span;
  ULONG64                              Addr;
  ULONG                                SegId;
  uint32_t                             Form = RKG_SEG_FORM_NONE;
  uint32_t                             ApR;                 // 光圈核对的结论
  uint32_t                             MmuReady;            // 1 = vop_mmu 就绪：段地址是光圈的 IOVA
  uint32_t                             ApPlanOk;            // 1 = 取到了光圈规划（就绪且有基址）
  ULONG                                Source;
  ULONG                                PlaneCount;
  ULONG                                Port;
  ULONG                                Mode;
  ULONG                                Index;
  ULONG                                Layer;
  ULONG                                Slot;
  ULONG                                Open;
  uint32_t                             Was[RKG_DISP_MPO_FLIP_OVERLAYS];
  uint32_t                             WasOn[RKG_DISP_MPO_FLIP_OVERLAYS];
  uint32_t                             Enc;
  uint32_t                             Csc;
  uint32_t                             PathR;
  uint32_t                             PathMask = 0u;
  int32_t                              Value = 0;
  CHAR                                 Text[192];
  CHAR                                 Note[192];

  if (Out == NULL) {
    return FALSE;
  }
  RtlZeroMemory(Out, sizeof(*Out));
  Out->Port = RKG_DISP_PORT_COUNT;
  Out->Plane = 1u;
  PendId[0] = 0;
  PendId[1] = 0;
  if (Disp == NULL || Call == NULL) {
    return FALSE;
  }
  Dev = Call->Dev;
  Source = Call->Source;
  PlaneCount = Call->PlaneCount;
  if (Dev == NULL || Call->ppPlanes == NULL || Set == NULL || PlaneCount == 0u || Source >= RKG_DISP_SRC_COUNT) {
    RkgDispMpoFlipReject(Disp, Call, 0, Out, RKG_DISP_MPO_FL_PARAM, RKG_DISP_MPO_WF_NONE, (int32_t)PlaneCount, NULL);
    return FALSE;
  }
  Port = RkgDispMpoSourcePort(Disp, Source, NULL);
  if (Port == RKG_DISP_MPO_PORT_NONE || Port >= RKG_DISP_PORT_COUNT) {
    (VOID)RtlStringCbPrintfA(Text, sizeof(Text), "Tgt[0].Feed %lu, Tgt[1].Feed %lu, target mask 0x%lx%s",
                             (ULONG)Disp->Tgt[0].Feed, (ULONG)Disp->Tgt[1].Feed, (ULONG)Disp->Src[Source].TargetMask,
                             (RkgDispCalcMpoDpOnlySource((uint32_t)Source, Disp->Src[Source].TargetMask) != 0u)
                                 ? "; target 2 (displayport) has no overlay plane"
                                 : "");
    RkgDispMpoFlipReject(Disp, Call, RKG_DISP_PORT_COUNT, Out, RKG_DISP_MPO_FL_WINDOW, RKG_DISP_MPO_WF_WINDOW, 0,
                         Text);
    return FALSE;
  }
  Out->Port = Port;
  // 与核对同一限制：复制源（掩码 0x3、0x5、0x6、0x7）的叠加层不能仅在一个口上启用。关窗与仅桌面层的调用不在此拒绝。
  if (RkgDispCalcMpoCloneReject(Disp->Src[Source].TargetMask, (Set->On & ~1u) != 0u ? 1u : 0u) != 0u) {
    Layer = ((Set->On & 2u) != 0u) ? 1u : 2u;
    Index = Set->Index[Layer];
    Out->Plane = (Index != RKG_DISP_MPO_LS_NONE) ? Index : 0u;
    Out->Layer = Layer;
    (VOID)RtlStringCbPrintfA(Text, sizeof(Text), "clone: %s share source %lu (target mask 0x%lx); "
                             "this flip has an overlay but the MPO write table and completion record have only one port",
                             RkgDispCalcMpoCloneTargetsName(Disp->Src[Source].TargetMask), (ULONG)Source,
                             (ULONG)Disp->Src[Source].TargetMask);
    RkgDispMpoFlipReject(Disp, Call, Port, Out, RKG_DISP_MPO_FL_COUNT, RKG_DISP_MPO_WF_NONE, (int32_t)PlaneCount, Text);
    return FALSE;
  }
  // 就绪位与光圈规划在这一笔里不变：取一次，逐个开着的平面都用它。就绪而表没建时取不到规划，开着的平面按表未建
  // 拒绝（接管路径建表之后才置就绪，这一支只在预期之外的情况下出现）。
  MmuReady = RkgVopMmuReady();
  RtlZeroMemory(&Ap, sizeof(Ap));
  RtlZeroMemory(&ApPlan, sizeof(ApPlan));
  ApPlanOk = (MmuReady != 0u && RkgVopMmuTablePlan(&ApPlan) != 0u && ApPlan.ApertureBase != 0u) ? 1u : 0u;
  if (MmuReady == 0u) {
    // 退役连续块之后光圈是唯一可扫描段；vop_mmu 未就绪时光圈不可用，叠加层翻页拒绝并写原因（对象、字段、取值）。
    (VOID)RtlStringCbPrintfA(Text, sizeof(Text),
                             "vop_mmu not ready: aperture segment unavailable, this overlay surface cannot be scanned");
    RkgDispMpoFlipReject(Disp, Call, Port, Out, RKG_DISP_MPO_FL_RANGE, RKG_DISP_MPO_WF_PA, 0, Text);
    return FALSE;
  }
  PathGeom = (RkgDispDeskGeomReadOk(Disp, Port, &DeskGeom) != 0u) ? &DeskGeom : NULL;
  // 池与放行的平面数：开关 0 与探测档放行 1 个平面，池只有一个平面时也是 1（RkgDispCalcMpoLimits）。
  Mode = RkgDispCalcMpoMode(Disp->Plane.Mpo);
  (VOID)RkgDispMpoPoolCalc(Disp, Port, (Mode != 0u) ? Mode : 1u, &Pool);
  RkgDispCalcMpoLimits(Mode, Pool.Planes, &Limits);
  if (Limits.CheckPlanes < PlaneCount) {
    (VOID)RtlStringCbPrintfA(Text, sizeof(Text), "Mpo %lu allows %lu plane(s), the pool gives %lu (state %lu: %s)",
                             (ULONG)Disp->Plane.Mpo, (ULONG)Limits.CheckPlanes, (ULONG)Pool.Planes, (ULONG)Pool.State,
                             RkgDispCalcMpoPoolName(Pool.Reason));
    RkgDispMpoFlipReject(Disp, Call, Port, Out, RKG_DISP_MPO_FL_COUNT, RKG_DISP_MPO_WF_NONE, (int32_t)PlaneCount,
                         Text);
    return FALSE;
  }
  // ---- 逐个叠加层（层 1、层 2）：开着的读上下文、分配记录与段地址，提了而关着的记进 CloseMask（写点把这一层记成
  // 关掉），没提的不动（WDK：没提的平面照旧显示）。平面在表里的次序不限，按归位结果 Set->Index 取；窗口与混合器要等
  // 下面的分派算完才填 ----
  RtlZeroMemory(&In, sizeof(In));
  RtlZeroMemory(Pl, sizeof(Pl));
  RtlZeroMemory(Was, sizeof(Was));
  In.Port = Port;
  In.Planes = PlaneCount;
  In.MaxPlanes = Limits.CheckPlanes;
  In.PoolPlanes = Pool.Planes;
  In.DeskWin = Pool.Desktop.Win;
  SrcRec = &Disp->Src[Source];
  In.ScreenW = SrcRec->Mode.Width;
  In.ScreenH = SrcRec->Mode.Height;
  In.DeskPa = DeskPa;
  In.SysStatus0 = RkgDispMpoRead(Disp, RKG_DISP_VOP2_SYS_STATUS0);   // Cluster 写表的电源核对用实值
  // 叠加窗口的 R2Y 与 CSC 随写表写：编码取本口记下的线路编码（Wire.Port[] 是唯一的记录），没写过时按 RGB。
  Enc = RkgDispWireEncodingNow(Disp, Port);
  Csc = RkgDispCalcYuvCsc(Disp->Tgt[Port].SetTimingColorSpace);
  for (Layer = 1; Layer <= RKG_DISP_MPO_FLIP_OVERLAYS; Layer++) {
    Slot = Layer - 1u;
    Index = Set->Index[Layer];
    if (Index == RKG_DISP_MPO_LS_NONE) {
      continue;                              // 这次没提这一层：窗口照旧显示，写点不动它
    }
    Out->Plane = (uint32_t)Index;
    Out->Layer = (uint32_t)Layer;
    P = (Index < PlaneCount) ? Call->ppPlanes[Index] : NULL;
    if (P == NULL) {
      RkgDispMpoFlipReject(Disp, Call, Port, Out, RKG_DISP_MPO_FL_PARAM, RKG_DISP_MPO_WF_NONE, (int32_t)Index,
                           "an overlay plane is null");
      return FALSE;
    }
    if ((Set->On & (1u << Layer)) == 0u) {
      In.CloseMask |= 1u << Slot;            // 提了而关着：不进写清单，写点把这一层的窗口关掉
      continue;
    }
    if (P->ContextCount == 0u || P->ppContextData == NULL || P->ppContextData[0] == NULL) {
      RkgDispMpoFlipReject(Disp, Call, Port, Out, RKG_DISP_MPO_FL_CONTEXT, RKG_DISP_MPO_WF_NONE,
                           (int32_t)P->ContextCount, "no context data with a segment address");
      return FALSE;
    }
    Ctx = P->ppContextData[0];
    SegId = (ULONG)Ctx->SegmentId;
    Addr = (ULONG64)Ctx->SegmentAddress.QuadPart;
    if (SegId != RkgDispCalcFlipSeg(MmuReady)) {
      (VOID)RtlStringCbPrintfA(Text, sizeof(Text), "the plane context segment is %lu (the aperture segment is %lu), "
                               "address 0x%016llx", (ULONG)SegId, (ULONG)RKG_SEG_APERTURE, (ULONG64)Addr);
      RkgDispMpoFlipReject(Disp, Call, Port, Out, RKG_DISP_MPO_FL_RANGE, RKG_DISP_MPO_WF_PA, (int32_t)Addr, Text);
      return FALSE;
    }
    // ---- 分配记录：宽高、行距、格式与布局进写表入参，由写表按分配与源矩形核（与核对同一份判据） ----
    AllocSt = RkgAllocQueryFlip(Ctx->hAllocation, Dev, &Alloc);
    if (!NT_SUCCESS(AllocSt) || Alloc.Width == 0u || Alloc.Height == 0u || Alloc.Pitch == 0u || Alloc.Format == 0u) {
      (VOID)RtlStringCbPrintfA(Text, sizeof(Text), "allocation %p: status 0x%08lx, %lux%lu pitch %lu format %lu",
                               Ctx->hAllocation, (ULONG)AllocSt, (ULONG)Alloc.Width, (ULONG)Alloc.Height,
                               (ULONG)Alloc.Pitch, (ULONG)Alloc.Format);
      RkgDispMpoFlipReject(Disp, Call, Port, Out, RKG_DISP_MPO_FL_RECORD, RKG_DISP_MPO_WF_ALLOC, 0, Text);
      return FALSE;
    }
    // 段地址换算成 PA：整块长度按格式与布局算（线性 RGB 与打包 YUV 是行距 × 高，半平面 YUV 是色度起点加色度平面，
    // AFBC 是超块头加数据区，都由 RkgDispCalcMpoPlaneSpan 给），核的是窗口要扫的整块落在段内。
    if (RkgDispCalcMpoPlaneSpan(Alloc.Format, Alloc.Layout, Alloc.Pitch, Alloc.Height, Alloc.ChromaOffset, &Span) == 0u ||
        Span == 0u) {
      (VOID)RtlStringCbPrintfA(Text, sizeof(Text), "format %lu layout %lu pitch %lu height %lu chroma offset 0x%llx: "
                               "no plane length", (ULONG)Alloc.Format, (ULONG)Alloc.Layout, (ULONG)Alloc.Pitch,
                               (ULONG)Alloc.Height, (ULONG64)Alloc.ChromaOffset);
      RkgDispMpoFlipReject(Disp, Call, Port, Out, RKG_DISP_MPO_FL_RANGE, RKG_DISP_MPO_WF_PA,
                           (int32_t)(uint32_t)(Addr & 0xFFFFFFFFu), Text);
      return FALSE;
    }
    // 段地址就是光圈的 IOVA，按光圈核对。长度规则由 RkgDispCalcMpoPlaneSpan 给：
    // 线性是行距 × 高，半平面 YUV 加色度平面，AFBC 是超块头加数据区。
    if (ApPlanOk == 0u) {
      (VOID)RtlStringCbPrintfA(Text, sizeof(Text), "segment address 0x%016llx of %llu bytes: vop_mmu is ready but its "
                               "page table is not built", (ULONG64)Addr, (ULONG64)Span);
      RkgDispMpoFlipReject(Disp, Call, Port, Out, RKG_DISP_MPO_FL_RANGE, RKG_DISP_MPO_WF_PA,
                           (int32_t)(uint32_t)(Addr & 0xFFFFFFFFu), Text);
      return FALSE;
    }
    Ap.Segment = (uint32_t)SegId;
    Ap.Base = ApPlan.ApertureBase;
    Ap.Size = ApPlan.ApertureSize;
    Ap.Addr = Addr;
    Ap.Len = Span;
    ApR = RkgDispCalcApCheck(&Ap, &Form);
    if (ApR != RKG_DISP_AP_OK) {
      (VOID)RtlStringCbPrintfA(Text, sizeof(Text), "segment address 0x%016llx of %llu bytes is not usable in the "
                               "aperture (base 0x%llx, size 0x%x, %s)", (ULONG64)Addr, (ULONG64)Span,
                               (ULONG64)ApPlan.ApertureBase, ApPlan.ApertureSize,
                               (ApR == RKG_DISP_AP_FORM) ? "segment-offset form (2)"
                                                         : "outside the aperture or not page aligned");
      RkgDispMpoFlipReject(Disp, Call, Port, Out, RKG_DISP_MPO_FL_RANGE, RKG_DISP_MPO_WF_PA,
                           (int32_t)(uint32_t)(Addr & 0xFFFFFFFFu), Text);
      return FALSE;
    }
    // 首页与末页的表项：撤下之后它们指向 VidMm 的哑页，这时写扫描地址会扫到哑页内容。
    ApR = RkgVopMmuScanCheck(Addr, Span);
    if (ApR != RKG_VOPMMU_SCAN_OK) {
      (VOID)RtlStringCbPrintfA(Text, sizeof(Text), "segment address 0x%016llx of %llu bytes: %s (the aperture is "
                               "base 0x%llx of 0x%x bytes)", (ULONG64)Addr, (ULONG64)Span,
                               (ApR == RKG_VOPMMU_SCAN_DUMMY)
                                   ? "a dummy page in the first or last page table entry"
                                   : "vop_mmu is ready but its page table is not built",
                               (ULONG64)ApPlan.ApertureBase, ApPlan.ApertureSize);
      RkgDispMpoFlipReject(Disp, Call, Port, Out, RKG_DISP_MPO_FL_RANGE, RKG_DISP_MPO_WF_PA,
                           (int32_t)(uint32_t)(Addr & 0xFFFFFFFFu), Text);
      return FALSE;
    }
    Pa[Slot] = Addr;
    PendId[Slot] = P->PresentId;
    // 写表入参与核对同一份拼法：平面属性与分配记录搬进纯结构，先裁 ClipRect 并换到本口目标坐标。
    // 窗口、读通道号与总线号要等分派算完才填（这一步只搬平面与分配）；SCALE 继续交原写表拒绝，保留原字段与原因。
    RkgDispMpoPlaneFromAttr(&P->PlaneAttributes, (uint32_t)Layer, 0u, &Alloc, &Pl[Slot]);
    // 拉伸质量按翻页的规则换算：系统翻页给 0（枚举没有定义），核对时对同一平面给 2（HIGH），按 0 写表会把核对试算
    // 的横向双三次写成双线性。核对一侧经同一个搬运函数，仍按原值判。
    Pl[Slot].StretchQuality = RkgDispCalcMpoFlipQuality(Pl[Slot].StretchQuality);
    PathR = RkgDispCalcMpoOverlayPath(&Pl[Slot], PathGeom, SrcRec->Mode.Width, SrcRec->Mode.Height, &Mapped,
                                      &In.ScreenW, &In.ScreenH);
    if (PathR == RKG_DISP_MPO_PATH_REJ_CLIP) {
      (VOID)RtlStringCbPrintfA(Text, sizeof(Text), "clip: src %ld,%ld,%ld,%ld dst %ld,%ld,%ld,%ld clip "
                               "%ld,%ld,%ld,%ld is empty after clipping", (LONG)Pl[Slot].SrcLeft, (LONG)Pl[Slot].SrcTop,
                               (LONG)Pl[Slot].SrcRight, (LONG)Pl[Slot].SrcBottom, (LONG)Pl[Slot].DstLeft,
                               (LONG)Pl[Slot].DstTop, (LONG)Pl[Slot].DstRight, (LONG)Pl[Slot].DstBottom,
                               (LONG)Pl[Slot].ClipLeft, (LONG)Pl[Slot].ClipTop, (LONG)Pl[Slot].ClipRight,
                               (LONG)Pl[Slot].ClipBottom);
      RkgDispMpoFlipReject(Disp, Call, Port, Out, RKG_DISP_MPO_FL_WINPLAN, RKG_DISP_MPO_WF_DST,
                           (int32_t)Pl[Slot].ClipRight, Text);
      return FALSE;
    }
    if (Mapped.SrcLeft != Pl[Slot].SrcLeft || Mapped.SrcTop != Pl[Slot].SrcTop ||
        Mapped.SrcRight != Pl[Slot].SrcRight || Mapped.SrcBottom != Pl[Slot].SrcBottom ||
        Mapped.DstLeft != Pl[Slot].DstLeft || Mapped.DstTop != Pl[Slot].DstTop ||
        Mapped.DstRight != Pl[Slot].DstRight || Mapped.DstBottom != Pl[Slot].DstBottom) {
      PathMask |= 1u << Slot;
    }
    Pl[Slot] = Mapped;
    if (Slot == 0) {
      In.Layer = Layer;
      In.OverBlend = (uint32_t)P->PlaneAttributes.Blend.Value;
    } else {
      In.Layer2 = Layer;
      In.Over2Blend = (uint32_t)P->PlaneAttributes.Blend.Value;
    }
  }
  // ---- 叠加窗口的分派：每层按这一次调用分到池里的哪个窗口（与核对同一个纯函数 RkgDispCalcMpoAssign）。状态由平面表
  // 与现有记录一起算："没列出而开着"取开着的记录（RkgDispMpoOpenBits），当前所在的窗口取 MpoFlipWin；没列出而开着的
  // 层要留在原窗口，所以必须把它的原窗口交进去。 ----
  RtlZeroMemory(&AsgIn, sizeof(AsgIn));
  RtlZeroMemory(&Asg, sizeof(Asg));
  Open = RkgDispMpoOpenBits(Disp, Source);
  AsgIn.Pool = &Pool;
  for (Layer = 1; Layer <= RKG_DISP_MPO_FLIP_OVERLAYS; Layer++) {
    Slot = Layer - 1u;
    Index = Set->Index[Layer];
    // 这一层调用之前的窗口：开着的记录（MpoFlipWin）与它的有效位（MpoFlipWinOn）。编号 0 是 CLUSTER0，所以
    // "有没有"看有效位，不看编号。
    WasOn[Slot] = (((Open & (1u << Slot)) != 0u) &&
                   ((InterlockedCompareExchange(&Disp->Plane.MpoFlipWinOn[Source], 0, 0) & (1L << Layer)) != 0)) ? 1u : 0u;
    Was[Slot] = (WasOn[Slot] != 0u)
                    ? (uint32_t)InterlockedCompareExchange(&Disp->Plane.MpoFlipWin[Source][Layer], 0, 0)
                    : 0u;
    AsgIn.Layer[Slot].WasWin = Was[Slot];
    AsgIn.Layer[Slot].WasOn = WasOn[Slot];
    if (Index != RKG_DISP_MPO_LS_NONE) {
      if ((Set->On & (1u << Layer)) != 0u) {
        AsgIn.Layer[Slot].State = RKG_DISP_MPO_AS_ON;
        AsgIn.Layer[Slot].Need = RkgDispCalcMpoPlaneNeed(Pl[Slot].Format, Pl[Slot].Layout);
      } else {
        AsgIn.Layer[Slot].State = RKG_DISP_MPO_AS_OFF;
        AsgIn.Layer[Slot].Need = RKG_DISP_MPO_NEED_ANY;
      }
    } else if ((Open & (1u << Slot)) != 0u) {
      AsgIn.Layer[Slot].State = RKG_DISP_MPO_AS_OPEN;
      AsgIn.Layer[Slot].Need = RKG_DISP_MPO_NEED_ANY;
    }
  }
  if (RkgDispCalcMpoAssign(&AsgIn, &Asg) != RKG_DISP_MPO_AS_OK) {
    // 分派算不出窗口：整次拒绝，一笔不写。平面序号按分派点出的那一层换回调用里的序号，原因串用分派的原文。
    Index = (Asg.Layer >= 1u && Asg.Layer <= RKG_DISP_MPO_FLIP_OVERLAYS) ? Set->Index[Asg.Layer]
                                                                        : RKG_DISP_MPO_LS_NONE;
    Out->Layer = Asg.Layer;
    RkgDispMpoFlipRejectNote(Disp, Call, Port, (Index != RKG_DISP_MPO_LS_NONE) ? (ULONG)Index : (ULONG)Asg.Layer,
                             Asg.Layer, RKG_DISP_MPO_FL_WINDOW, RKG_DISP_MPO_WF_WINDOW, (int32_t)Asg.Value, Asg.Why);
    Out->Plane = 1u;
    return FALSE;
  }
  In.OverWin = Asg.Win[0];
  In.Over2Win = Asg.Win[1];
  In.OverMixerOff = Asg.Item[0].MixerOff;
  In.Over2MixerOff = Asg.Item[1].MixerOff;
  // ---- 这次要关的窗口（按窗口，不按层）：分派给出的是记录里此前开着、这一笔没有层落在它上面的窗口。已经关着的
  // 窗口不再排笔（省一次提交，与关窗路径"已经关着就不写"一致）：读一次它的使能寄存器，块内偏移按窗口类别取。 ----
  for (Layer = 0; Layer < RKG_DISP_MPO_FLIP_OVERLAYS; Layer++) {
    RKG_DISP_LAYER_WIN  Win;
    uint32_t            MstOff;
    uint32_t            CtrlOff;

    if ((Asg.CloseOn & (1u << Layer)) == 0u) {
      continue;
    }
    if (RkgDispCalcLayerWindow(Asg.Close[Layer], &Win) == 0u ||
        RkgDispCalcMpoWinRegs(Asg.Close[Layer], &MstOff, &CtrlOff) == 0u) {
      continue;                                  // 池给的窗口一定有寄存器块：防御，不留不能核的项
    }
    if ((RkgDispMpoRead(Disp, Win.Offset + CtrlOff) & RKG_DISP_LAYER_WIN_EN) == 0u) {
      continue;
    }
    In.CloseWin[Layer] = Asg.Close[Layer];
    In.CloseOn |= 1u << Layer;
  }
  // ---- 开着的层按分到的池项拼写表入参：窗口、读通道号与总线号取分派的那一项；YUV 平面补色度起点与本口线路的矩阵
  // 选择（与核对同一个函数 RkgDispCalcMpoYuvCsc，输出色彩空间取本口目标的记录）。 ----
  for (Layer = 1; Layer <= RKG_DISP_MPO_FLIP_OVERLAYS; Layer++) {
    Slot = Layer - 1u;
    if ((Set->Index[Layer] == RKG_DISP_MPO_LS_NONE) || ((Set->On & (1u << Layer)) == 0u)) {
      continue;
    }
    WinIn = (Slot == 0) ? &In.Over : &In.Over2;
    Pl[Slot].Window = Asg.Win[Slot];
    RkgDispCalcMpoPlaneWinIn(&Pl[Slot], &Asg.Item[Slot], In.ScreenW, In.ScreenH, Pa[Slot], Enc, Csc, WinIn);
    if (RkgDispCalcMpoYuvFormat(Pl[Slot].Format, &YuvFmt) == 0u) {
      continue;
    }
    RtlZeroMemory(&CscIn, sizeof(CscIn));
    RtlZeroMemory(&CscOut, sizeof(CscOut));
    CscIn.ColorSpace = Pl[Slot].ColorSpace;
    CscIn.OutputColorSpace = Disp->Tgt[Port].SetTimingColorSpace;
    CscIn.Encoding = Enc;
    CscIn.WireCsc = Csc;
    if (RkgDispCalcMpoYuvCsc(&CscIn, &CscOut) != RKG_DISP_MPO_YUV_OK) {
      // 核对放行的组合翻页不会再拒：走到这里说明核对与翻页的输入不一致，整次拒绝并写原因
      Index = Set->Index[Layer];
      (VOID)RtlStringCbPrintfA(Text, sizeof(Text), "yuv plane %s: color space %lu on output color space %lu: %s",
                               YuvFmt.Name, (ULONG)Pl[Slot].ColorSpace, (ULONG)CscIn.OutputColorSpace,
                               (CscOut.Why != NULL) ? CscOut.Why : "no matrix");
      RkgDispMpoFlipRejectNote(Disp, Call, Port, (ULONG)Index, Layer, RKG_DISP_MPO_FL_WINPLAN,
                               RKG_DISP_MPO_WF_COLOR_SPACE,
                               (int32_t)((CscOut.WhyCode == RKG_DISP_MPO_YUV_WHY_OUTPUT) ? CscIn.OutputColorSpace
                                                                                          : CscIn.ColorSpace),
                               Text);
      RtlZeroMemory(Out, sizeof(*Out));
      Out->Port = Port;
      Out->Plane = 1u;
      return FALSE;
    }
    WinIn->ChromaOffset = Pl[Slot].ChromaOffset;
    WinIn->Y2r = CscOut.Y2r;
    WinIn->YuvCsc = CscOut.Csc;
  }
  // ---- 桌面窗口的混合器：层 0 在叠加层之上（WDK：层 0 是最上面的平面），按层 0 的状态与这一帧之后开着的叠加层定
  // （RkgDispCalcMpoDeskBlend）。层 0 没列在这次的表里时沿用本口上一次列出时的状态，层 0 的状态由
  // RkgDispCalcMpoLayer0Plan 算（与只提层 0 的翻页同一个纯函数）。这一帧之后开着的叠加层 = 这次开着
  // 的层，加上这次没提而此前开着的层（WDK：没提的平面保持原样显示）。
  {
    ULONG    Before = RkgDispMpoOpenBits(Disp, Source);
    ULONG    ListedOv = (Set->Listed >> 1) & 3u;
    ULONG    Written = ((In.Layer != 0u) ? 1u : 0u) | ((In.Layer2 != 0u) ? 2u : 0u);
    uint32_t Prev;
    uint32_t Blend = 0u;
    uint32_t L0;

    Prev = (uint32_t)InterlockedCompareExchange(&RkgDispMpoLayer0State[Port], 0, 0);
    if ((Set->Listed & 1u) != 0u && (Set->On & 1u) != 0u) {
      P = (Set->Index[0] < PlaneCount) ? Call->ppPlanes[Set->Index[0]] : NULL;
      Blend = (P != NULL) ? (uint32_t)P->PlaneAttributes.Blend.Value : 0u;
    }
    L0 = RkgDispCalcMpoLayer0Plan(Set->Listed, Set->On, Blend, Prev, NULL);
    if ((Set->Listed & 1u) != 0u) {
      InterlockedExchange(&RkgDispMpoLayer0State[Port], (LONG)L0);
    }
    In.DeskMixerOff = Pool.Desktop.MixerOff;
    In.DeskBlend = RkgDispCalcMpoDeskBlend(L0, (uint32_t)(Written | (Before & ~ListedOv)));
  }
  // ---- 排写清单（纯函数）：任一平面被拒就整次拒绝，写清单作废、一个寄存器都不写 ----
  if (RkgDispCalcMpoFlipTable(&In, Out) != RKG_DISP_MPO_FL_OK) {
    const RKG_DISP_MPO_WIN_IN *Bad;

    // 写表拒绝时把那一层的入参原文一并写出：字段名说"哪一样"，这里给取值的语境（矩形、有效区、行距与地址）。
    // 纯函数报的 Plane 是层号（1 或 2），日志要的是平面在调用里的序号，按归位结果换回去。
    Layer = (Out->Layer >= 1u && Out->Layer <= RKG_DISP_MPO_FLIP_OVERLAYS) ? Out->Layer : Out->Plane;
    Bad = (Layer == 2u) ? &In.Over2 : &In.Over;
    (VOID)RtlStringCbPrintfA(Text, sizeof(Text), "window %lu src %ld,%ld,%ld,%ld dst %ld,%ld,%ld,%ld screen %lux%lu "
                             "pitch %lu pa 0x%016llx format %lu", (ULONG)Bad->Window, (LONG)Bad->SrcLeft,
                             (LONG)Bad->SrcTop, (LONG)Bad->SrcRight, (LONG)Bad->SrcBottom, (LONG)Bad->DstLeft,
                             (LONG)Bad->DstTop, (LONG)Bad->DstRight, (LONG)Bad->DstBottom, (ULONG)In.ScreenW,
                             (ULONG)In.ScreenH, (ULONG)Bad->Pitch, (ULONG64)Bad->Pa, (ULONG)Bad->Format);
    Value = Out->Value;
    Index = (Layer >= 1u && Layer <= RKG_DISP_MPO_FLIP_OVERLAYS) ? Set->Index[Layer] : RKG_DISP_MPO_LS_NONE;
    (VOID)RkgDispMpoFlipRejectNote(Disp, Call, Port, (Index != RKG_DISP_MPO_LS_NONE) ? Index : Out->Plane, Layer,
                                   Out->Result, Out->Field, Value, Text);
    RtlZeroMemory(Out, sizeof(*Out));
    Out->Port = Port;
    Out->Plane = 1u;
    return FALSE;
  }
  Out->OvPath = PathMask;
  Out->OvPresentId[0] = PendId[0];
  Out->OvPresentId[1] = PendId[1];
  // ---- 补充行（前几十帧）：层换窗口、关掉不再用的窗口、YUV 平面的矩阵与色度地址。层与窗口的对应只有变化时才写：
  // 同一层同一对窗口连着几帧不变时 Was 与分到的窗口相等，不出这一行。 ----
  for (Layer = 1; Layer <= RKG_DISP_MPO_FLIP_OVERLAYS; Layer++) {
    Slot = Layer - 1u;
    if (((Set->On & (1u << Layer)) != 0u) && WasOn[Slot] != 0u && Was[Slot] != Asg.Win[Slot]) {
      (VOID)RtlStringCbPrintfA(Note, sizeof(Note), "layer %lu moved from %s to %s", (ULONG)Layer,
                               RkgDispMpoWinName(Was[Slot]), RkgDispMpoWinName(Asg.Win[Slot]));
      RkgDispMpoFlipNote(Disp, Source, Port, Note);
    }
  }
  for (Layer = 0; Layer < RKG_DISP_MPO_FLIP_OVERLAYS; Layer++) {
    if ((In.CloseOn & (1u << Layer)) == 0u) {
      continue;
    }
    (VOID)RtlStringCbPrintfA(Note, sizeof(Note), "overlay %s closed, no layer lands on it (region0_ctrl win_en 0 and "
                             "uv_swap 0, ctrl0 y2r 0)", RkgDispMpoWinName(In.CloseWin[Layer]));
    RkgDispMpoFlipNote(Disp, Source, Port, Note);
  }
  for (Layer = 1; Layer <= RKG_DISP_MPO_FLIP_OVERLAYS; Layer++) {
    LONG Cfg;
    LONG PrevCfg;

    Slot = Layer - 1u;
    if (Out->OvPresent[Slot] == 0u || Out->OvIsCl[Slot] != 0u ||
        Out->OvPlan[Slot].E.Writes != RKG_DISP_MPO_WIN_YUV_WRITES) {
      continue;                                  // 仅对 YUV 平面写出这一行（Esmart 的 14 笔）
    }
    WinIn = (Slot == 0) ? &In.Over : &In.Over2;
    (VOID)RkgDispCalcMpoYuvFormat(Pl[Slot].Format, &YuvFmt);
    (VOID)RtlStringCbPrintfA(Note, sizeof(Note), "plane %lu layer %lu window %s yuv %s y2r %lu csc %s uv 0x%08lX",
                             (ULONG)Set->Index[Layer], (ULONG)Layer, RkgDispMpoWinName(Out->OvWin[Slot]),
                             YuvFmt.Name, (ULONG)WinIn->Y2r, RkgDispMpoCscName(WinIn->YuvCsc),
                             (ULONG)Out->OvPlan[Slot].E.W[7].Val);
    Cfg = (LONG)(((Out->OvWin[Slot] & 0xFFu) << 16) | ((YuvFmt.Code & 0xFFu) << 8) |
                 ((WinIn->Y2r & 0xFu) << 4) | (WinIn->YuvCsc & 0xFu));
    PrevCfg = InterlockedExchange(&mMpoYuvCfg[Port][Slot], Cfg);
    if (PrevCfg != Cfg && InterlockedCompareExchange(&RkgDispMpoNoteSeen[Port], 0, 0) >= (LONG)RKG_DISP_MPO_NOTE_LOG_FIRST) {
      RkgDispMpoEdgeNote(Disp, 3u, Source, Port, Note);
    } else {
      RkgDispMpoFlipNote(Disp, Source, Port, Note);
    }
  }
  // Esmart 叠加窗口的缩放行：系统翻页给的拉伸质量原值、写表实际用的值（RkgDispCalcMpoFlipQuality 换算后）与写进
  // SCL_CTRL 的值。核对行只有核对时的拉伸质量，这一行给出翻页时的值，用来判 SCL_CTRL 的滤波位是按哪一个拉伸质量
  // 算的。InputFlags 一并写出：独立翻页（IndependentFlipExclusive，0x10）与经桌面合成的翻页给的平面属性可以不同。
  for (Layer = 1; Layer <= RKG_DISP_MPO_FLIP_OVERLAYS; Layer++) {
    LONG Cfg;
    LONG PrevScl;
    LONG Nth;

    Slot = Layer - 1u;
    if (Out->OvPresent[Slot] == 0u || Out->OvIsCl[Slot] != 0u) {
      continue;
    }
    WinIn = (Slot == 0) ? &In.Over : &In.Over2;
    Index = Set->Index[Layer];
    P = (Index < PlaneCount) ? Call->ppPlanes[Index] : NULL;
    Cfg = (LONG)(((Out->OvWin[Slot] & 0xFFu) << 24) | ((WinIn->StretchQuality & 0xFu) << 20) |
                 (Out->OvPlan[Slot].E.SclCtrl & 0x000FFFFFu));
    // 记录为 0 表示这一层的窗口刚打开（关窗时清记录）或开机后第一次：限次计数从头算，使每次开窗之后的稳态值都能
    // 写出，不被此前的变化用完额度。
    PrevScl = InterlockedExchange(&mMpoSclCfg[Port][Slot], Cfg);
    if (PrevScl == Cfg) {
      continue;
    }
    if (PrevScl == 0) {
      InterlockedExchange(&mMpoSclSeen[Port], 0);
    }
    Nth = InterlockedIncrement(&mMpoSclSeen[Port]);
    if (Nth > (LONG)RKG_DISP_MPO_NOTE_LOG_FIRST) {
      continue;                                  // 限次：之后只计数
    }
    (VOID)RtlStringCbPrintfA(Note, sizeof(Note), "layer %lu window %s StretchQuality %lu->%lu SCL_CTRL 0x%08lX "
                             "(plane %lu InputFlags 0x%lx, change %ld of at most %lu)", (ULONG)Layer,
                             RkgDispMpoWinName(Out->OvWin[Slot]),
                             (P != NULL) ? (ULONG)P->PlaneAttributes.StretchQuality : 0u,
                             (ULONG)WinIn->StretchQuality, (ULONG)Out->OvPlan[Slot].E.SclCtrl, (ULONG)Index,
                             (P != NULL) ? (ULONG)P->InputFlags.Value : 0u, Nth, (ULONG)RKG_DISP_MPO_NOTE_LOG_FIRST);
    RkgDispMpoEdgeNote(Disp, 3u, Source, Port, Note);
  }
  // 走通的这次：通过行由调用方在写完之后记（RkgDispMpoFlipPassNote），这里只计数。
  InterlockedIncrement(&Disp->Plane.MpoFlipCount);
  return TRUE;
}

// 只提层 0（不提叠加层）的第 3 版翻页：层 0 的状态记进本口的 RkgDispMpoLayer0State（与列出叠加层的翻页同一个
// 纯函数 RkgDispCalcMpoLayer0Plan），本口有开着的叠加层时给一张写桌面混合器四笔的清单
// （RkgDispCalcMpoDeskOnlyTable），由翻页本体与桌面地址同一笔 CFG_DONE 写出去。本口没有开着的叠加层时给空清单，
// 一笔混合器都不写：桌面之下只有背景，混合器按不透明。求不到口时也给空清单，由翻页本体按口拒绝（与列出叠加层的
// 翻页同一支）。层 0 没列在这次的表里时调用方不走这一支。中断同步里调：不拿锁、不分配。
_Use_decl_annotations_
VOID
RkgDispMpoDeskOnlyPrepare (PRKG_DISP Disp, RKG_DISP_MPO_CALL *Call, const RKG_DISP_MPO_LAYER_SET *Set,
                           RKG_DISP_MPO_FLIP *Flip)
{
  const DXGK_MULTIPLANE_OVERLAY_PLANE3 *P;
  RKG_DISP_MPO_LOG_REC                  Rec;
  RKG_DISP_MPO_POOL                     Pool;
  ULONG                                 Port;
  ULONG                                 Mode;
  ULONG                                 Open;
  uint32_t                              Prev;
  uint32_t                              Next;
  uint32_t                              Blend = 0u;
  uint32_t                              DeskBlend;
  LONG                                  Nth;

  if (Flip == NULL) {
    return;
  }
  RtlZeroMemory(Flip, sizeof(*Flip));
  Flip->Port = RKG_DISP_PORT_COUNT;
  if (Disp == NULL || Call == NULL || Set == NULL || Call->Source >= RKG_DISP_SRC_COUNT) {
    return;
  }
  Port = RkgDispMpoSourcePort(Disp, Call->Source, NULL);
  if (Port == RKG_DISP_MPO_PORT_NONE || Port >= RKG_DISP_PORT_COUNT) {
    return;
  }
  // ---- 层 0 的状态：列着而关着 → 隐藏，列着而开着 → 按平面的混合值，没列 → 沿用 ----
  if ((Set->On & 1u) != 0u) {
    P = (Set->Index[0] < Call->PlaneCount) ? Call->ppPlanes[Set->Index[0]] : NULL;
    Blend = (P != NULL) ? (uint32_t)P->PlaneAttributes.Blend.Value : 0u;
  }
  Prev = (uint32_t)InterlockedCompareExchange(&RkgDispMpoLayer0State[Port], 0, 0);
  Next = RkgDispCalcMpoLayer0Plan(Set->Listed, Set->On, Blend, Prev, NULL);
  if ((Set->Listed & 1u) != 0u) {
    InterlockedExchange(&RkgDispMpoLayer0State[Port], (LONG)Next);
  }
  Open = RkgDispMpoOpenBits(Disp, Call->Source);
  DeskBlend = RkgDispCalcMpoDeskBlend(Next, Open);
  // 层 0 的状态在这一支里变了的那些帧写一行：每口前 RKG_DISP_MPO_FLIP_LOG_FIRST 次写出，之后只计数。
  if (Next != Prev) {
    Nth = InterlockedIncrement(&RkgDispMpoDeskOnlySeen[Port]);
    if (Nth <= (LONG)RKG_DISP_MPO_FLIP_LOG_FIRST) {
      RtlZeroMemory(&Rec, sizeof(Rec));
      Rec.Kind = RKG_DISP_MPO_LOG_DESK_ONLY;
      Rec.Version = 3u;
      Rec.Source = Call->Source;
      Rec.Nth = (ULONG)Nth;
      Rec.Mpo = Disp->Plane.Mpo;
      Rec.PlaneCount = Call->PlaneCount;
      Rec.Port = Port;
      Rec.SetOld = Prev;               // 层 0 的上一次状态
      Rec.SetNew = Next;               // 这一次的状态
      Rec.Reason = DeskBlend;          // 桌面混合器这一次的取值
      Rec.Close = Open;                // 这一帧之后本口开着的叠加层
      RkgDispMpoFlipLogPut(Disp, &Rec);
    }
  }
  if (Open == 0u) {
    return;                            // 没有开着的叠加层：一笔混合器都不写
  }
  Mode = RkgDispCalcMpoMode(Disp->Plane.Mpo);
  (VOID)RkgDispMpoPoolCalc(Disp, Port, (Mode != 0u) ? Mode : 1u, &Pool);
  (VOID)RkgDispCalcMpoDeskOnlyTable((uint32_t)Port, Pool.Desktop.MixerOff, DeskBlend, Flip);
}

// ---- 一笔提交的完成记账（规则见 dispout_mpo.h 的 RKG_DISP_MPO_SET） ----
// 待生效的一笔与已生效的一笔在 RKG_DISP 里分开存（层 0 的编号在 Src[]，叠加层在 MpoPend*/MpoScan*，位图与序号在
// 末尾一组）。下面四个函数把它们拼成纯结构与写回，记账本身由纯函数做（主机单测核对）。只在中断同步里调。
static VOID
RkgDispMpoPendGet (PRKG_DISP Disp, ULONG Source, RKG_DISP_MPO_SET *Set)
{
  ULONG Layer;

  RtlZeroMemory(Set, sizeof(*Set));
  Set->Layers = (uint32_t)InterlockedCompareExchange(&Disp->Plane.MpoPendLayers[Source], 0, 0);
  Set->Closed = (uint32_t)InterlockedCompareExchange(&Disp->Plane.MpoPendClosed[Source], 0, 0);
  Set->Id[0] = (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Disp->Src[Source].PendingPresentId, 0, 0);
  for (Layer = 1; Layer < RKG_DISP_MPO_MAX_PLANES; Layer++) {
    Set->Id[Layer] = (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Disp->Plane.MpoPendId[Source][Layer], 0, 0);
    Set->Mst[Layer] = (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Disp->Plane.MpoPendPa[Source][Layer], 0, 0);
  }
}

static VOID
RkgDispMpoPendStore (PRKG_DISP Disp, ULONG Source, const RKG_DISP_MPO_SET *Set)
{
  ULONG Layer;

  InterlockedExchange64((volatile LONG64 *)&Disp->Src[Source].PendingPresentId, (LONG64)Set->Id[0]);
  for (Layer = 1; Layer < RKG_DISP_MPO_MAX_PLANES; Layer++) {
    InterlockedExchange64((volatile LONG64 *)&Disp->Plane.MpoPendId[Source][Layer], (LONG64)Set->Id[Layer]);
    InterlockedExchange64((volatile LONG64 *)&Disp->Plane.MpoPendPa[Source][Layer], (LONG64)Set->Mst[Layer]);
  }
  InterlockedExchange(&Disp->Plane.MpoPendClosed[Source], (LONG)Set->Closed);
  InterlockedExchange(&Disp->Plane.MpoPendLayers[Source], (LONG)Set->Layers);
}

static VOID
RkgDispMpoScanGet (PRKG_DISP Disp, ULONG Source, RKG_DISP_MPO_SET *Set)
{
  ULONG Layer;

  RtlZeroMemory(Set, sizeof(*Set));
  Set->Closed = (uint32_t)InterlockedCompareExchange(&Disp->Plane.MpoScanClosed[Source], 0, 0);
  Set->Id[0] = (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Disp->Src[Source].ScanPresentId, 0, 0);
  for (Layer = 1; Layer < RKG_DISP_MPO_MAX_PLANES; Layer++) {
    Set->Id[Layer] = (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Disp->Plane.MpoScanId[Source][Layer], 0, 0);
    Set->Mst[Layer] = (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Disp->Plane.MpoScanPa[Source][Layer], 0, 0);
  }
}

// 写回已生效的一笔：前后各把序号锁加 1（奇数 = 正在写），DPC 据此判读到的是不是一致的一份。
static VOID
RkgDispMpoScanStore (PRKG_DISP Disp, ULONG Source, const RKG_DISP_MPO_SET *Set)
{
  ULONG Layer;

  InterlockedIncrement(&Disp->Plane.MpoScanGen[Source]);
  InterlockedExchange64((volatile LONG64 *)&Disp->Src[Source].ScanPresentId, (LONG64)Set->Id[0]);
  for (Layer = 1; Layer < RKG_DISP_MPO_MAX_PLANES; Layer++) {
    InterlockedExchange64((volatile LONG64 *)&Disp->Plane.MpoScanId[Source][Layer], (LONG64)Set->Id[Layer]);
    InterlockedExchange64((volatile LONG64 *)&Disp->Plane.MpoScanPa[Source][Layer], (LONG64)Set->Mst[Layer]);
  }
  InterlockedExchange(&Disp->Plane.MpoScanClosed[Source], (LONG)Set->Closed);
  InterlockedIncrement(&Disp->Plane.MpoScanGen[Source]);
}

typedef struct _RKG_DISP_MPO_PEND_CTX {
  PRKG_DISP Disp;
  ULONG     Source;
  ULONG     Layer;
  ULONG64   Id;
  ULONG64   Mst;
  BOOLEAN   Closed;
} RKG_DISP_MPO_PEND_CTX;

static BOOLEAN
RkgDispMpoPendSync (PVOID Ctx)
{
  RKG_DISP_MPO_PEND_CTX *C = (RKG_DISP_MPO_PEND_CTX *)Ctx;
  RKG_DISP_MPO_SET       Set;
  RKG_DISP_MPO_LOG_REC   Rec;
  ULONG64                Old = 0;
  ULONG64                OldId[RKG_DISP_MPO_MAX_PLANES];
  LONG                   Tag;
  LONG                   Nth;

  // 这一笔的第一层打写组序号：发布之前它比已发布的序号大，中断不会提前判它生效。同一笔里其后的层沿用这个序号，
  // 同一帧里的几次调用合成一笔。0 留作"没有"，回绕到 0 时取 1（多等一次发布）。
  if (InterlockedCompareExchange(&C->Disp->Plane.MpoFlipTag[C->Source], 0, 0) == 0) {
    Tag = InterlockedCompareExchange(&C->Disp->Plane.MpoCommitSeq[C->Source], 0, 0) + 1;
    InterlockedExchange(&C->Disp->Plane.MpoFlipTag[C->Source], (Tag != 0) ? Tag : 1);
  }
  RkgDispMpoPendGet(C->Disp, C->Source, &Set);
  // 前一次的编号要被盖掉：系统按 MaxQueuedMultiPlaneOverlayFlipVSync = 0 不应送来这种输入（规则见 dispout_mpo.h 的
  // RKG_DISP_MPO_SET），出现时写一行层与两个编号，供开发板核对。这里在中断同步里，行经日志环由 DPC 写出。
  if (RkgDispCalcMpoSetOverwrite(&Set, (uint32_t)C->Layer, C->Id, &Old) != 0u) {
    Nth = InterlockedIncrement(&C->Disp->Plane.MpoPendOverwrite);
    if (Nth == 1 || (Nth % 256) == 0) {
      RtlZeroMemory(&Rec, sizeof(Rec));
      Rec.Kind = RKG_DISP_MPO_LOG_OVERWRITE;
      Rec.Source = C->Source;
      Rec.Nth = (ULONG)Nth;
      Rec.Layer = C->Layer;
      Rec.P[0].PresentId = Old;
      Rec.P[1].PresentId = C->Id;
      Rec.Value = InterlockedCompareExchange(&C->Disp->Plane.MpoFlipTag[C->Source], 0, 0);
      RkgDispMpoFlipLogPut(C->Disp, &Rec);
    }
    // 被盖掉的那一个编号没有写进硬件、也没有显示：翻页日志记成已取消。
    RtlZeroMemory(OldId, sizeof(OldId));
    OldId[C->Layer] = Old;
    RkgDispHwfqRetire(C->Disp, C->Source, 1ul << C->Layer, OldId, FALSE);
  }
  RkgDispCalcMpoSetPut(&Set, (uint32_t)C->Layer, C->Id, C->Mst, (C->Closed != FALSE) ? 1u : 0u);
  RkgDispMpoPendStore(C->Disp, C->Source, &Set);
  return TRUE;
}

// 写点在 DIRQL 的中断同步里直接记；PASSIVE 的写点（模式切换时关叠加窗口）经 RkgDispMpoRecSync 进中断同步。
VOID
RkgDispMpoPend (_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Layer, _In_ ULONG64 Id, _In_ ULONG64 Mst,
                _In_ BOOLEAN Closed)
{
  RKG_DISP_MPO_PEND_CTX C;

  if (Disp == NULL || Source >= RKG_DISP_SRC_COUNT || Layer >= RKG_DISP_MPO_MAX_PLANES) {
    return;
  }
  C.Disp = Disp;
  C.Source = Source;
  C.Layer = Layer;
  C.Id = Id;
  C.Mst = Mst;
  C.Closed = Closed;
  RkgDispMpoRecSync(Disp, RkgDispMpoPendSync, &C);
}

VOID
RkgDispMpoPendDrop (_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Layers)
{
  RKG_DISP_MPO_SET Set;
  ULONG            Layer;

  if (Disp == NULL || Source >= RKG_DISP_SRC_COUNT) {
    return;
  }
  RkgDispMpoPendGet(Disp, Source, &Set);
  for (Layer = 0; Layer < RKG_DISP_MPO_MAX_PLANES; Layer++) {
    if ((Layers & (1u << Layer)) != 0u) {
      Set.Id[Layer] = 0u;
      Set.Mst[Layer] = 0u;
    }
  }
  Set.Layers &= ~(uint32_t)Layers;
  Set.Closed &= ~(uint32_t)Layers;
  RkgDispMpoPendStore(Disp, Source, &Set);
  if (Set.Layers == 0u && InterlockedCompareExchange64((volatile LONG64 *)&Disp->Src[Source].PendingPa, 0, 0) == 0) {
    InterlockedExchange(&Disp->Plane.MpoFlipTag[Source], 0);   // 一层都不剩、层 0 也没有地址在等：没有待生效的一笔
  }
}

VOID
RkgDispMpoScanPut (_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ const RKG_DISP_MPO_SET *Set)
{
  RKG_DISP_MPO_SET Scan;

  if (Disp == NULL || Set == NULL || Source >= RKG_DISP_SRC_COUNT || Set->Layers == 0u) {
    return;
  }
  RkgDispMpoPendDrop(Disp, Source, Set->Layers);
  RkgDispMpoScanGet(Disp, Source, &Scan);
  RkgDispCalcMpoSetLatch(Set, &Scan);
  RkgDispMpoScanStore(Disp, Source, &Scan);
  // 直接记成已生效的一笔没有写进硬件、也没有等到帧起点：翻页日志记成已取消（各层编号非 0 的才写）。
  RkgDispHwfqRetire(Disp, Source, (ULONG)Set->Layers, Set->Id, FALSE);
}

VOID
RkgDispMpoLatch (_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ BOOLEAN Confirmed)
{
  RKG_DISP_MPO_SET Pend;
  RKG_DISP_MPO_SET Scan;
  PRKG_DISP_SOURCE Src;
  ULONG64          Pa;

  if (Disp == NULL || Source >= RKG_DISP_SRC_COUNT) {
    return;
  }
  Src = &Disp->Src[Source];
  RkgDispMpoPendGet(Disp, Source, &Pend);
  RkgDispMpoScanGet(Disp, Source, &Scan);
  RkgDispCalcMpoSetLatch(&Pend, &Scan);
  // 层 0 的地址与各层编号同一笔生效：先搬地址（普通翻页按地址报，类型 3），再写已生效的一笔。确认过的是写进硬件的
  // 地址，不再需要"地址不可用也照报"的强制标记。
  Pa = (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Src->PendingPa, 0, 0);
  if (Pa != 0u) {
    InterlockedExchange64((volatile LONG64 *)&Src->ScanPa, (LONG64)Pa);
    InterlockedExchange(&Src->ScanSeq, InterlockedCompareExchange(&Src->PendingSeq, 0, 0));
    InterlockedExchange(&Src->ScanRefused, 0);
    InterlockedExchange64((volatile LONG64 *)&Src->PendingPa, 0);
  }
  RkgDispMpoScanStore(Disp, Source, &Scan);
  // 这一笔的各层编号写进翻页日志：有口确认这一笔扫上了屏时记已显示（时间戳取这次帧开始的计数），需要确认的口为 0
  // （这一笔在途时口关了）记已取消。
  RkgDispHwfqRetire(Disp, Source, (ULONG)Pend.Layers, Pend.Id, Confirmed);
  RtlZeroMemory(&Pend, sizeof(Pend));
  RkgDispMpoPendStore(Disp, Source, &Pend);
  InterlockedExchange(&Disp->Plane.MpoFlipTag[Source], 0);
}

ULONG
RkgDispMpoRecordsClear (_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Layer)
{
  RKG_DISP_MPO_SET Scan;
  ULONG            Cleared = 0;
  ULONG            Bit;

  if (Disp == NULL || Source >= RKG_DISP_SRC_COUNT || Layer < 1u || Layer >= RKG_DISP_MPO_MAX_PLANES) {
    return 0;
  }
  Bit = 1u << Layer;
  if (((ULONG)InterlockedCompareExchange(&Disp->Plane.MpoPendLayers[Source], 0, 0) & Bit) != 0u) {
    Cleared++;
  }
  RkgDispMpoPendDrop(Disp, Source, Bit);
  RkgDispMpoScanGet(Disp, Source, &Scan);
  if (Scan.Id[Layer] != 0u || Scan.Mst[Layer] != 0u) {
    Cleared++;
  }
  Scan.Id[Layer] = 0u;
  Scan.Mst[Layer] = 0u;
  Scan.Closed &= ~(uint32_t)Bit;
  RkgDispMpoScanStore(Disp, Source, &Scan);
  if (InterlockedExchange64((volatile LONG64 *)&Disp->PlaneDiag.MpoAccId[Source][Layer], 0) != 0) {
    Cleared++;
  }
  InterlockedExchange64((volatile LONG64 *)&Disp->PlaneDiag.MpoAccT[Source][Layer], 0);
  // 这一层用哪个窗口的记录：编号 0 是 CLUSTER0，所以按有效位判有没有、按位清
  if ((InterlockedAnd(&Disp->Plane.MpoFlipWinOn[Source], (LONG)~(1L << Layer)) & (1L << Layer)) != 0) {
    Cleared++;
  }
  InterlockedExchange(&Disp->Plane.MpoFlipWin[Source][Layer], 0);
  return Cleared;
}

ULONG
RkgDispMpoOpenBits (_In_ PRKG_DISP Disp, _In_ ULONG Source)
{
  RKG_DISP_MPO_SET Pend;
  RKG_DISP_MPO_SET Scan;

  if (Disp == NULL || Source >= RKG_DISP_SRC_COUNT) {
    return 0;
  }
  RkgDispMpoPendGet(Disp, Source, &Pend);
  RkgDispMpoScanGet(Disp, Source, &Scan);
  return (ULONG)RkgDispCalcMpoSetOpen(&Pend, &Scan);
}

VOID
RkgDispMpoPublish (_Inout_ PRKG_DISP Disp, _In_ ULONG Source)
{
  if (Disp == NULL || Source >= RKG_DISP_SRC_COUNT) {
    return;
  }
  InterlockedIncrement(&Disp->Plane.MpoCommitSeq[Source]);
  RkgDispQueueNoScanVsync(Disp, Source);
}

BOOLEAN
RkgDispMpoScanRead (_In_ PRKG_DISP Disp, _In_ ULONG Source, _Out_ RKG_DISP_MPO_SET *Scan)
{
  LONG  Gen;
  ULONG Try;

  RtlZeroMemory(Scan, sizeof(*Scan));
  if (Disp == NULL || Source >= RKG_DISP_SRC_COUNT) {
    return FALSE;
  }
  for (Try = 0; Try < 4u; Try++) {
    Gen = InterlockedCompareExchange(&Disp->Plane.MpoScanGen[Source], 0, 0);
    RkgDispMpoScanGet(Disp, Source, Scan);
    if ((Gen & 1) == 0 && InterlockedCompareExchange(&Disp->Plane.MpoScanGen[Source], 0, 0) == Gen) {
      return TRUE;
    }
  }
  return FALSE;
}

typedef struct _RKG_DISP_MPO_REC_SYNC {
  BOOLEAN (*Proc)(PVOID Ctx);
  PVOID   Ctx;
} RKG_DISP_MPO_REC_SYNC;

static BOOLEAN
RkgDispMpoRecSyncProc (PVOID Ctx)
{
  RKG_DISP_MPO_REC_SYNC *C = (RKG_DISP_MPO_REC_SYNC *)Ctx;

  return C->Proc(C->Ctx);
}

VOID
RkgDispMpoRecSync (_Inout_ PRKG_DISP Disp, _In_ BOOLEAN (*Proc)(_In_ PVOID Ctx), _In_ PVOID Ctx)
{
  RKG_DISP_MPO_REC_SYNC C;
  PGPU_DEVICE           Dev = (Disp != NULL) ? Disp->Owner : NULL;

  // 设扫描地址在 PASSIVE 或 DISPATCH 到达时不在中断同步里：经 RkgDxgkSynchronize 进入，与 ISR 的生效搬运互斥。
  // DIRQL 的调用方（设扫描地址的 DDI 与 ISR）已在中断同步里，直接执行。
  C.Proc = Proc;
  C.Ctx = Ctx;
  if (KeGetCurrentIrql() <= DISPATCH_LEVEL && Dev != NULL && Dev->IrqConnected &&
      RkgDxgkSynchronize(Dev, RkgDispMpoRecSyncProc, &C)) {
    return;
  }
  (VOID)Proc(Ctx);
}

// 关掉窗口 Closing 之后本源还有没有开着的叠加层：按驱动记录（RkgDispMpoOpenBits），去掉正在关的这一个窗口所在的层。
// 一层都不剩时把本口桌面窗口的混合器写成不透明（四笔，不发 CFG_DONE，由调用方的那一笔提交）。桌面在本口首槽、
// 不经混合器时不写。中断同步里跑：只读记录与池（池只读两个层序寄存器的记录），不等待、不分配。
static VOID
RkgDispMpoDeskMixOpaque (PRKG_DISP Disp, ULONG Port, ULONG Source, uint32_t Closing)
{
  RKG_DISP_MPO_POOL  Pool;
  RKG_DISP_WIN_WRITE W[RKG_DISP_MPO_MIX_COUNT];
  ULONG              Open;
  ULONG              Layer;
  ULONG              Mode;
  uint32_t           N;

  Open = RkgDispMpoOpenBits(Disp, Source);
  for (Layer = 1; Layer <= RKG_DISP_MPO_FLIP_OVERLAYS; Layer++) {
    // 正在关的窗口可能是 CLUSTER0（编号 0）：按有效位认出这一层，不按编号
    if ((InterlockedCompareExchange(&Disp->Plane.MpoFlipWinOn[Source], 0, 0) & (1L << Layer)) == 0) {
      continue;
    }
    if ((uint32_t)InterlockedCompareExchange(&Disp->Plane.MpoFlipWin[Source][Layer], 0, 0) == Closing) {
      Open &= ~(1u << (Layer - 1u));
    }
  }
  if (Open != 0u) {
    return;
  }
  Mode = RkgDispCalcMpoMode(Disp->Plane.Mpo);
  (VOID)RkgDispMpoPoolCalc(Disp, (uint32_t)Port, (Mode != 0u) ? Mode : 1u, &Pool);
  N = RkgDispCalcMpoMixerWrites(Pool.Desktop.MixerOff, 0u, W, RKG_DISP_MPO_MIX_COUNT);
  if (N != 0u) {
    RkgDispVop2WriteTable(Disp, W, (ULONG)N);
  }
}

_Use_decl_annotations_
VOID
RkgDispMpoFlipEmit (PRKG_DISP Disp, ULONG Port, ULONG Source, const RKG_DISP_MPO_FLIP *Table)
{
  RKG_DISP_LAYER_WIN Win;
  ULONG              I;
  ULONG              CommitSeq;
  uint32_t           MstOff;
  uint32_t           CtrlOff;
  uint32_t           ClosedWin[RKG_DISP_MPO_FLIP_OVERLAYS] = { 0u, 0u };
  uint32_t           CloseLuma[RKG_DISP_MPO_FLIP_OVERLAYS] = { 0u, 0u };
  uint32_t           CloseChroma[RKG_DISP_MPO_FLIP_OVERLAYS] = { 0u, 0u };
  uint32_t           OpenedWin[RKG_DISP_MPO_FLIP_OVERLAYS] = { 0u, 0u };
  uint32_t           OpenLuma[RKG_DISP_MPO_FLIP_OVERLAYS] = { 0u, 0u };
  uint32_t           OpenChroma[RKG_DISP_MPO_FLIP_OVERLAYS] = { 0u, 0u };
  CHAR               Note[192];

  if (Disp == NULL || Table == NULL || Disp->Vop2 == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return;
  }
  if (Table->Port != Port || Table->Count <= 1u || Table->Count > RKG_DISP_MPO_FLIP_WRITES) {
    return;
  }
  if (RkgDispPwrWindowBlocked(Disp, RKG_DISP_PWR_SKIP_MPO)) {
    return;                                  // Cluster 域关着（PwrPdOff）：这一批窗口写入整笔跳过（原因行写一次）
  }
  // 写硬件前取 Esmart 叠加窗口的开关边沿：由开变关时记下关前的亮度与色度地址，由关变开时记下本笔写入的亮度与色度地址。
  // 稳态逐帧翻页时窗口保持开着，不触发这两条边沿日志。
  for (I = 0; I < RKG_DISP_MPO_FLIP_OVERLAYS; I++) {
    if ((Table->CloseOn & (1u << I)) != 0u && RkgDispCalcMpoWinIsCluster(Table->CloseWin[I]) == 0u &&
        RkgDispCalcLayerWindow(Table->CloseWin[I], &Win) != 0u &&
        RkgDispCalcMpoWinRegs(Table->CloseWin[I], &MstOff, &CtrlOff) != 0u &&
        (RkgDispMpoRead(Disp, Win.Offset + CtrlOff) & RKG_DISP_LAYER_WIN_EN) != 0u) {
      ClosedWin[I] = Table->CloseWin[I];
      CloseLuma[I] = RkgDispMpoRead(Disp, Win.Offset + MstOff);
      CloseChroma[I] = RkgDispMpoRead(Disp, Win.Offset + RKG_DISP_WIN_MST_CBCR_OFF);
    }
    if (Table->OvPresent[I] != 0u && Table->OvIsCl[I] == 0u &&
        RkgDispCalcLayerWindow(Table->OvWin[I], &Win) != 0u &&
        RkgDispCalcMpoWinRegs(Table->OvWin[I], &MstOff, &CtrlOff) != 0u &&
        (RkgDispMpoRead(Disp, Win.Offset + CtrlOff) & RKG_DISP_LAYER_WIN_EN) == 0u) {
      OpenedWin[I] = Table->OvWin[I];
      OpenLuma[I] = Table->OvMst[I];
      OpenChroma[I] = (Table->OvPlan[I].E.Writes == RKG_DISP_MPO_WIN_YUV_WRITES) ? Table->OvPlan[I].E.W[7].Val : 0u;
    }
  }
  // 第 0 笔是桌面窗口的地址，归翻页本体写（它紧接着写同一笔 CFG_DONE，两批一起生效）。先写后记：清单里关窗的笔在
  // 最前面、各层的写表与混合器随后。
  // 读改写以软件缓存为底：Cluster 叠加窗口的 WIN_CTRL0 在表里写两笔（格式码与转换位、使能），后一笔取到前一笔
  // 写进去的值。窗口的全部状态（含 R2Y、CSC、RB 交换、读通道号与总线号）都在表里，没有表外的补写。
  RkgDispVop2WriteTable(Disp, &Table->W[1], (ULONG)(Table->Count - 1u));
  // 写完之后改记录：开着的每个叠加平面记下窗口（MpoFlipWin，关窗与复位按它找窗口）、编号与窗口 MST（待生效的一笔）；
  // 这次提了而关着的层记成关掉（编号 0）。先写后记：反过来时，PASSIVE 的写点与垂直同步之间插进一次锁存，
  // 完成就会在写入之前上报一帧。
  if (Source < RKG_DISP_SRC_COUNT) {
    for (I = 0; I < RKG_DISP_MPO_FLIP_OVERLAYS; I++) {
      if (Table->OvClose[I] != 0u) {
        // 这一层这一笔关掉了：记录里的窗口作废（编号 0 是 CLUSTER0，所以清有效位、编号顺带清 0）
        (VOID)InterlockedAnd(&Disp->Plane.MpoFlipWinOn[Source], (LONG)~(1L << (I + 1u)));
        InterlockedExchange(&Disp->Plane.MpoFlipWin[Source][I + 1u], 0);
        RkgDispMpoPend(Disp, Source, (ULONG)I + 1u, 0u, 0u, TRUE);
        continue;
      }
      // 层号是 1 或 2（RKG_DISP_MPO_LAYER_NONE 是关窗口的清单才写的，那一格本来就 Present = 0）
      if (Table->OvPresent[I] == 0u || Table->OvLayer[I] == 0u || Table->OvLayer[I] > RKG_DISP_MPO_FLIP_OVERLAYS) {
        continue;
      }
      // 先写编号再置有效位：别处按位认记录，位一置上读到的就是这一笔的编号（编号可以是 CLUSTER0）
      InterlockedExchange(&Disp->Plane.MpoFlipWin[Source][Table->OvLayer[I]], (LONG)Table->OvWin[I]);
      (VOID)InterlockedOr(&Disp->Plane.MpoFlipWinOn[Source], (LONG)(1L << Table->OvLayer[I]));
      RkgDispMpoPend(Disp, Source, Table->OvLayer[I], Table->OvPresentId[I], Table->OvMst[I], FALSE);
    }
  }
  // 关窗口的清单（各条关窗路径都经这里）：这一层关掉之后本源再没有开着的叠加层时，桌面窗口的混合器写回不透明，与关窗
  // 同一笔 CFG_DONE 生效——叠加层全关之后桌面之下只有背景，预乘 Alpha 会让桌面的 Alpha 透出背景色。还有别的层开着时
  // 不动：桌面的混合由多平面提交的写清单定（RkgDispCalcMpoDeskBlend）。
  if (Table->Layer == RKG_DISP_MPO_LAYER_NONE && Source < RKG_DISP_SRC_COUNT && (Table->CloseOn & 1u) != 0u) {
    RkgDispMpoDeskMixOpaque(Disp, Port, Source, Table->CloseWin[0]);
  }
  CommitSeq = RkgDispMpoCommitSeqOf(Disp, Source);
  for (I = 0; I < RKG_DISP_MPO_FLIP_OVERLAYS; I++) {
    if (ClosedWin[I] != 0u) {
      InterlockedExchange(&mMpoYuvCfg[Port][0], 0);
      InterlockedExchange(&mMpoYuvCfg[Port][1], 0);
      InterlockedExchange(&mMpoSclCfg[Port][0], 0);
      InterlockedExchange(&mMpoSclCfg[Port][1], 0);
      (VOID)RtlStringCbPrintfA(Note, sizeof(Note),
                               "esmart window %s closed: luma 0x%08lX chroma 0x%08lX, commit seq %lu",
                               RkgDispMpoWinName(ClosedWin[I]), (ULONG)CloseLuma[I], (ULONG)CloseChroma[I],
                               (ULONG)CommitSeq);
      RkgDispMpoEdgeNote(Disp, 3u, Source, Port, Note);
    }
    if (OpenedWin[I] != 0u) {
      (VOID)RtlStringCbPrintfA(Note, sizeof(Note),
                               "esmart window %s opened: luma 0x%08lX chroma 0x%08lX, commit seq %lu",
                               RkgDispMpoWinName(OpenedWin[I]), (ULONG)OpenLuma[I], (ULONG)OpenChroma[I],
                               (ULONG)CommitSeq);
      RkgDispMpoEdgeNote(Disp, 3u, Source, Port, Note);
    }
  }
}

// 全部平面关闭一笔（第 1 版或第 3 版的 RKG_DISP_MPO_OFF）的桌面层处置日志。Sum 是各目标的处置（位图按
// RKG_DISP_PORT_BIT 与 RKG_DISP_TGT_BIT_DP）：扫描地址在光圈之内而关了桌面窗口的一类另写要等自清的目标（wait mask）；
// 保持开启的一类写桌面窗口继续扫描的地址。翻页在 DIRQL 进入，经日志环由 DPC 写出；按（源，关平面分类，处置类别）
// 仅在首次出现时写出，此后仅计数。
_Use_decl_annotations_
VOID
RkgDispMpoAllOffNote (PRKG_DISP Disp, const RKG_DISP_MPO_CALL *Call, ULONG64 PresentId,
                      const RKG_DISP_MPO_ALLOFF_SUM *Sum)
{
  ULONG    Src;
  ULONG    Port;
  ULONG    Slot;
  ULONG    DeskWin;
  ULONG    CommitSeq;
  uint32_t RawKind = RKG_DISP_MPO_RAW_KIND_OFF_SYS;
  uint32_t Class;
  LONG     Nth;
  PCSTR    Reason;
  CHAR     Note[288];

  if (Disp == NULL || Call == NULL || Sum == NULL || Call->Source >= RKG_DISP_SRC_COUNT) {
    return;
  }
  Class = RkgDispCalcMpoAllOffClass(Sum->CloseMask, Sum->KeepMask, Sum->IdleMask);
  if (Class == RKG_DISP_ALLOFF_DESK_NONE) {
    return;                                  // 一个目标都没有接着本源：没有处置可写
  }
  Src = Call->Source;
  if (Call->Version == 1u) {
    Slot = 0u;
    Reason = "version 1 call";
  } else if (Call->PlaneCount == 0u) {
    Slot = 1u;
    Reason = "plane count 0";
  } else {
    RawKind = RkgDispMpoRawKindOf(Call);
    Slot = (RawKind == RKG_DISP_MPO_RAW_KIND_OFF_ID) ? 2u : 3u;
    Reason = (RawKind == RKG_DISP_MPO_RAW_KIND_OFF_ID) ? "present with all planes disabled"
                                                       : "system plane-off call";
  }
  Nth = InterlockedIncrement(&mMpoAllOffSeen[Src][Slot][Class - RKG_DISP_ALLOFF_DESK_IDLE]);
  if (Nth != 1) {
    return;
  }
  Port = RkgDispMpoSourcePort(Disp, Src, NULL);
  DeskWin = (Port < RKG_DISP_PORT_COUNT) ? Disp->Desk.DeskWin[Port] : 0u;
  CommitSeq = RkgDispMpoCommitSeqOf(Disp, Src);
  if (Class == RKG_DISP_ALLOFF_DESK_CLOSE) {
    (VOID)RtlStringCbPrintfA(Note, sizeof(Note),
                             "all planes off (%s, plane 0 present id %llu): %s on target mask 0x%lx (mst 0x%08llx, "
                             "wait mask 0x%lx), stays enabled on 0x%lx, not open on 0x%lx; open overlay windows "
                             "closed, commit seq %lu",
                             Reason, (ULONG64)PresentId, RkgDispCalcMpoAllOffDeskName(Class), (ULONG)Sum->CloseMask,
                             (ULONG64)Sum->CloseMst, (ULONG)Sum->WaitMask, (ULONG)Sum->KeepMask, (ULONG)Sum->IdleMask,
                             (ULONG)CommitSeq);
  } else if (Class == RKG_DISP_ALLOFF_DESK_KEEP) {
    (VOID)RtlStringCbPrintfA(Note, sizeof(Note),
                             "all planes off (%s, plane 0 present id %llu): %s (window %s) on target mask 0x%lx "
                             "scanning 0x%08llx, not open on 0x%lx; open overlay windows closed, commit seq %lu",
                             Reason, (ULONG64)PresentId, RkgDispCalcMpoAllOffDeskName(Class), RkgDispMpoWinName(DeskWin),
                             (ULONG)Sum->KeepMask, (ULONG64)Sum->KeepMst, (ULONG)Sum->IdleMask, (ULONG)CommitSeq);
  } else {
    (VOID)RtlStringCbPrintfA(Note, sizeof(Note),
                             "all planes off (%s, plane 0 present id %llu): %s on target mask 0x%lx; open overlay "
                             "windows closed, commit seq %lu",
                             Reason, (ULONG64)PresentId, RkgDispCalcMpoAllOffDeskName(Class), (ULONG)Sum->IdleMask,
                             (ULONG)CommitSeq);
  }
  RkgDispMpoEdgeNote(Disp, Call->Version, Src, Port, Note);
}

// =====================================================================================================================
// 诊断：0xE03 出参末尾的多平面叠加状态
// =====================================================================================================================
// 只在 PASSIVE 调（escape.c 的 RkgEscDispState）。读层序、归属、池与叠加窗口的几个寄存器，全是只读：不写寄存器、
// 不发 CFG_DONE、不拿锁、不分配、不写日志（池与翻页的拒绝原因已按"同一原因只写第一次"写进日志，这里再写就是重复行占满）。
// 没读成的地方一律留 0，让 gpudiag 这一行显示不出数，而不是显示一个猜的值。Regs 为 FALSE 时一个寄存器都不读
// （池的层序在没有软件记录时要读硬件，所以池也不算）；不读的原因由调用方在同一次查询的 Gamma 块里写出。
_Use_decl_annotations_
VOID
RkgDispMpoStateFill (PRKG_DISP Disp, BOOLEAN Regs, RKG_DISP_MPO_STATE *Out)
{
  RKG_DISP_MPO_PORT_STATE *P;
  RKG_DISP_MPO_POOL        Pool;
  RKG_DISP_LAYER_WIN       Win;
  ULONG                    Port;
  ULONG                    Src;
  ULONG                    Slot;
  ULONG                    Total;
  uint32_t                 Mode;
  LONG                     Why;

  if (Out == NULL) {
    return;
  }
  RtlZeroMemory(Out, sizeof(*Out));
  Out->Size = sizeof(*Out);
  Out->Version = RKG_DISP_MPO_STATE_VERSION;
  if (Disp == NULL) {
    return;                                  // 没有显示上下文：整块留 0，与 rkgpu_disp_state 的口径一致
  }
  Out->Mpo = Disp->Plane.Mpo;
  Out->MpoCapsOn = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->Plane.MpoCapsOn, 0, 0);
  Out->FlipCount = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->Plane.MpoFlipCount, 0, 0);
  // 每源被拒的次数 = 该源 44 格的合计（每格是"某个原因"或"某个字段"的被拒次数）；按原因的分格不进出参，只在拒绝行里。
  // 出参里按源定长的数组只有 2 项（RKG_DISP_DIAG_SRCS，旧读者按字节读这一块），这里只搬源 0、1。
  Total = 0;
  for (Src = 0; Src < RKG_DISP_DIAG_SRCS; Src++) {
    for (Slot = 0; Slot < RTL_NUMBER_OF(Disp->Plane.MpoFlipRejects[0]); Slot++) {
      Out->RejSrc[Src] += (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->Plane.MpoFlipRejects[Src][Slot], 0, 0);
    }
    Total += Out->RejSrc[Src];
  }
  Out->RejTotal = Total;
  // 最近一次拒绝：原因码为 0（RKG_DISP_MPO_FL_OK）就是一次都没拒过——上下文是清零分配的，拒绝从不带 OK。
  Why = InterlockedCompareExchange((volatile LONG *)&Disp->PlaneDiag.MpoLastRejWhy, 0, 0);
  if (Why == 0) {
    Out->LastSrc = 0xFFu;
  } else {
    Out->LastSrc = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->PlaneDiag.MpoLastRejSrc, 0, 0);
    Out->LastPlane = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->PlaneDiag.MpoLastRejPlane, 0, 0);
    Out->LastLayer = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->PlaneDiag.MpoLastRejLayer, 0, 0);
    Out->LastPort = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->PlaneDiag.MpoLastRejPort, 0, 0);
    Out->LastWhy = (ULONG)Why;
    Out->LastField = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->PlaneDiag.MpoLastRejField, 0, 0);
    Out->LastValue = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->PlaneDiag.MpoLastRejValue, 0, 0);
    (VOID)RtlStringCbCopyNA(Out->LastText, sizeof(Out->LastText), Disp->PlaneDiag.MpoLastRejText, sizeof(Out->LastText) - 1);
  }
  // 每口的池：开关为 0 时按 1 算一遍布局（与启动日志同一个口径），这样关着也能看到池排出来的窗口。
  Mode = RkgDispCalcMpoMode(Disp->Plane.Mpo);
  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    P = &Out->Port[Port];
    P->Port = Port;
    P->Feed = (ULONG)Disp->Tgt[Port].Feed;
    P->OverlayOn = Disp->Plane.MpoOverlayOn[Port][0];     // 0xE03 的这块只报层 1 的那一格（结构布局不动）
    if (P->Feed < RKG_DISP_SRC_COUNT) {
      P->ScanPa = (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Disp->Plane.MpoScanPa[P->Feed][1], 0, 0);
      P->ScanId = (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Disp->Plane.MpoScanId[P->Feed][1], 0, 0);
    }
    if (!Regs) {
      continue;
    }
    (VOID)RkgDispMpoPoolCalc(Disp, Port, (Mode != 0u) ? Mode : 1u, &Pool);
    P->Planes = (ULONG)Pool.Planes;
    P->DesktopWin = Pool.Desktop.Win;
    P->OverlayWin = Pool.Overlay.Win;
    // 现读叠加窗口的使能位与扫描地址：窗口关着时 MST 留着关之前的地址（硬件就是这样），所以两个量都给出来。
    // 块内偏移按窗口类别（Esmart 的使能位在 +0x10、MST 在 +0x14；Cluster 在 +0x00 与 +0x10）。
    if (Pool.Planes >= 2u && RkgDispCalcLayerWindow(Pool.Overlay.Win, &Win) != 0) {
      uint32_t MstOff = 0u;
      uint32_t CtrlOff = 0u;

      (VOID)RkgDispCalcMpoWinRegs(Pool.Overlay.Win, &MstOff, &CtrlOff);
      P->WinEn = RkgDispMpoRead(Disp, Win.Offset + CtrlOff) & RKG_DISP_LAYER_WIN_EN;
      P->WinPa = (ULONG64)RkgDispMpoRead(Disp, Win.Offset + MstOff);
    }
  }
}

// 0xE03 末尾的两个多平面 DDI 的计数，第 2 版加每源最近一次完成上报：只搬计数、能力与上报记录的最近
// 一次取值，不读寄存器、不拿锁、不写日志。每个量原子读；两个 DDI 同时在跑时各项之间可能差一次调用，只用于诊断。
_Use_decl_annotations_
VOID
RkgDispMpoDdiStateFill (PRKG_DISP Disp, RKG_DISP_MPO_DDI_STATE *Out)
{
  ULONG Src;
  ULONG k;

  if (Out == NULL) {
    return;
  }
  RtlZeroMemory(Out, sizeof(*Out));
  Out->Size = sizeof(*Out);
  Out->Version = RKG_DISP_MPO_DDI_STATE_VERSION;
  if (Disp == NULL) {
    return;
  }
  // 出参里每源的数组只有 2 项（RKG_DISP_DIAG_SRCS）：旧读者按字节读这一块，源数改 3 时它不能变长。
  for (Src = 0; Src < RKG_DISP_DIAG_SRCS; Src++) {
    Out->CheckCalls[Src] = (ULONG)InterlockedCompareExchange(&Disp->Plane.MpoCheckCalls[Src], 0, 0);
    Out->CheckPass[Src] = (ULONG)InterlockedCompareExchange(&Disp->PlaneDiag.MpoCheckPass[Src], 0, 0);
    Out->CheckReject[Src] = (ULONG)InterlockedCompareExchange(&Disp->PlaneDiag.MpoCheckRejects[Src], 0, 0);
    Out->CapsCalls[Src] = (ULONG)InterlockedCompareExchange(&Disp->Plane.MpoCapsCalls[Src], 0, 0);
    for (k = 0; k < RTL_NUMBER_OF(Out->CapsLast[0]); k++) {
      Out->CapsLast[Src][k] = (ULONG)InterlockedCompareExchange(&Disp->PlaneDiag.MpoCapsLast[Src][k], 0, 0);
    }
  }
  Out->CheckEmpty = (ULONG)InterlockedCompareExchange(&Disp->PlaneDiag.MpoCheckEmpty, 0, 0);
  Out->CheckNoSource = (ULONG)InterlockedCompareExchange(&Disp->PlaneDiag.MpoCheckNoSource, 0, 0);
  Out->CapsBadSource = (ULONG)InterlockedCompareExchange(&Disp->PlaneDiag.MpoCapsBadSource, 0, 0);
  // 第 2 版：每源最近一次完成上报。Now 与各时刻同一个钟，工具据此算"多久以前"；DoneId 只有 DPC 写，这里读到的可能
  // 比通知晚一帧，只用于诊断。
  Out->Now = GpuNow100ns();
  for (Src = 0; Src < RKG_DISP_DIAG_SRCS; Src++) {
    RKG_DISP_MPO_VSYNC_REC *V = &Out->Vsync[Src];

    for (k = 0; k < RTL_NUMBER_OF(V->RepId); k++) {
      V->RepId[k] = (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Disp->PlaneDiag.MpoRepId[Src][k], 0, 0);
      V->DoneId[k] = Disp->PlaneDiag.MpoDoneId[Src][k];
      V->AccId[k] = (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Disp->PlaneDiag.MpoAccId[Src][k], 0, 0);
      V->AccT[k] = (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Disp->PlaneDiag.MpoAccT[Src][k], 0, 0);
    }
    V->RepT = (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Disp->PlaneDiag.MpoRepT[Src], 0, 0);
    V->ChangeT = (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Disp->PlaneDiag.MpoRepChangeT[Src], 0, 0);
    V->RepKind = (ULONG)InterlockedCompareExchange(&Disp->PlaneDiag.MpoRepKind[Src], 0, 0);
    V->WaitLines = (ULONG)InterlockedCompareExchange(&Disp->PlaneDiag.MpoWaitLines[Src], 0, 0);
  }
}
