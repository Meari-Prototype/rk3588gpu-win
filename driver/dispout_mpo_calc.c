// dispout_mpo_calc.c：多平面叠加的纯函数——图层池规划（每口的桌面窗口与叠加窗口表，或不可用原因）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：DSP-MPO-POOL、DSP-MPO-CHECK、DSP-MPO-FLIP、DSP-MPO-VSYNC、DSP-MPO-AFBC、DSP-BOOT-BUGC
// 窗口、槽、混合器、读通道号与电源域的寄存器事实 [EXT-VOP]。
// 本文件不包含 rk3588gpu.h/ntddk.h，类型用 uint32_t 等，才能进主机单测 test/run-disp.ps1 的 hosttest_mpo。
// 只算不写：窗口的启用、提交与撤回由 dispout_mpo.c 执行。混合器与槽的算法不在这里重写：
//   两者都已经在 dispout_calc.c 里带单测（RkgDispCalcMixer、RkgDispCalcLayer*），这里只调用，
//   免得两处各算一遍。原型写在下面（dispout.h 带内核头，本文件不包含它）。
#include "dispout_mpo.h"
#include "dispout_calc.h"   // 叠加层路径换算的纯输入、输出与 RkgDispCalcMpoPathMap

uint32_t RkgDispCalcLayerWindow(uint32_t Window, RKG_DISP_LAYER_WIN *Out);
uint32_t RkgDispCalcCursorWindowOf(uint32_t Port);   // 一个口的光标窗口（dispout_calc.c）
uint32_t RkgDispCalcScanAddrUsable(uint64_t Pa);   // 桌面 MST 的可用判据（定义在 dispout_calc.c，本文件的构建也链接它）
// 蓝屏目的地的整面核对（定义在 dispout_calc.c，本文件的构建也链接它）。
uint64_t RkgDispCalcFlipSpan(uint32_t Width, uint32_t Height, uint32_t Pitch);
uint64_t RkgDispCalcAfbcTotal(uint32_t Width, uint32_t Height);
uint32_t RkgDispCalcLayerSlotRange(uint32_t PortSel, uint32_t Port, uint32_t *FirstSlot, uint32_t *LastSlot);
uint32_t RkgDispCalcLayerFindSlot(uint32_t LayerSel, uint32_t FirstSlot, uint32_t LastSlot, uint32_t LayerSelId,
                                  uint32_t *Slot);
uint32_t RkgDispCalcLayerOwner(uint32_t PortSel, uint32_t PortOffset);
uint32_t RkgDispCalcMixer(uint32_t PortSel, uint32_t LayerSel, uint32_t Vp, uint32_t LayerSelId,
                          RKG_DISP_MIXER *Out);
uint32_t RkgDispCalcScaleFactor(uint32_t Mode, uint32_t Src, uint32_t Dst);   // 与克隆模式共用的缩放因子算式
uint32_t RkgDispCalcMpoPathMap(const RKG_DISP_MPO_PATH_IN *In, RKG_DISP_MPO_PATH_OUT *Out);
const char *RkgDispCalcMpoPathName(uint32_t Result);
// Esmart 桌面窗口的 11 笔写表（定义在 dispout_calc.c）：层 0 在 Esmart 桌面上的写表也按它排。
uint32_t RkgDispCalcLayerWindowWrites(uint32_t Window, uint64_t Pa, const RKG_DISP_WIN_GEOM *Geom,
                                      RKG_DISP_WIN_WRITE *Out, uint32_t Max);
// 同上，多带一个横向放大的滤波码：层 0 的桌面按拉伸质量传 2（双三次）。
uint32_t RkgDispCalcLayerWindowWritesFilter(uint32_t Window, uint64_t Pa, const RKG_DISP_WIN_GEOM *Geom,
                                            uint32_t FilterX, RKG_DISP_WIN_WRITE *Out, uint32_t Max);

// ---- 每口的窗口布局 -------------------------------------------------------------------------------------------------
// 上下次序按 WDK 的层号：层 0 在最上（"The top plane (in the z-direction) has index zero"
// [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgk_multiplane_overlay_plane3.md:55-57]）。
// 每口的槽区间自上而下是：光标窗口（最上面一格）、承载层 0 的桌面窗口、层 1 的叠加窗口、层 2 的叠加窗口。光标是系统
// 单独的指针平面，不属于多平面叠加的层号。
// 桌面窗口是固件点着的那个 ESMART（第二个口 ESMART0、第一个口 ESMART2），DeskCluster 开着时换成 CLUSTER
// （换窗成功后写进"当前桌面窗口"的记录，池按记录算）。叠加窗口按桌面布局查表（槽号在层序写定之后）：
//   第一个口 ESMART2 桌面（槽 6）：层 1 CLUSTER3（槽 5）、层 2 CLUSTER2（槽 4）——开发板状态 A 的层序原样可用；
//   第一个口 CLUSTER2 桌面（槽 6）：层 1 CLUSTER3（槽 5）、层 2 ESMART2（槽 4）——换窗时层序把 CLUSTER2 与 ESMART2 对调；
//   第二个口 ESMART0 桌面（槽 2）：层 1 CLUSTER1（槽 1），CLUSTER0 归第二个口时层 2 是 CLUSTER0（槽 0）；
//   第二个口 CLUSTER1 桌面（槽 2）：层 1 ESMART0（槽 1），CLUSTER0 归第二个口时层 1 CLUSTER0（槽 1）、层 2 ESMART0（槽 0）。
// 第二个口有几格由 CLUSTER0 的归属决定：`OVL_PORT_SEL` 的集群 0 归属字段（`cluster0_sel_port`，bit16 起 2 位，见
// RkgDispLayerWin 的 PortOffset）指向 VP0 时它不能进池（目标 2 的桌面窗口用它），叠加窗口之下只剩槽 1，没有层 2；
// 指向第二个口时它是 VP1 区间里最底的一格（槽 0），第二个口与第一个口一样有四个槽、三个窗口 [DSP-MPO-POOL]。
typedef struct _RKG_DISP_MPO_PORTSEL {
  uint32_t Over[2];    // 层 1、层 2 的叠加窗口（自上而下）
  // 叠加窗口的个数（1 或 2）。不能用 0 当“没有窗口”：CLUSTER0 的窗口编号就是 0。
  uint32_t NOver;
} RKG_DISP_MPO_PORTSEL;

// CLUSTER0 归 VP0（目标 2 在已提交拓扑，或接管之前）时的布局。
static const RKG_DISP_MPO_PORTSEL RkgDispMpoPortSelVp0[RKG_DISP_PORT_COUNT][2] = {
    // 端口 0 = VP2，槽 4..7：缺省桌面 ESMART2；DeskCluster bit0 换 CLUSTER2。光标 ESMART3 在槽 7。
    { { { RKG_DISP_WIN_CLUSTER3, RKG_DISP_WIN_CLUSTER2 }, 2u }, { { RKG_DISP_WIN_CLUSTER3, RKG_DISP_WIN_ESMART2 }, 2u } },
    // 端口 1 = VP1，槽 1..3（目标 2 报出来之后）：缺省桌面 ESMART0；bit1 换 CLUSTER1。光标 ESMART1 在槽 3。
    // 叠加窗口之下只剩槽 1 那一格，没有层 2。
    { { { RKG_DISP_WIN_CLUSTER1, 0u }, 1u }, { { RKG_DISP_WIN_ESMART0, 0u }, 1u } },
};

// CLUSTER0 归第二个口时（目标 2 不在已提交拓扑）的布局：第二个口四格，与第一个口同构。
static const RKG_DISP_MPO_PORTSEL RkgDispMpoPortSelVp1[RKG_DISP_PORT_COUNT][2] = {
    // 端口 0 的两张布局没有 CLUSTER0，与上面一张逐个相同。
    { { { RKG_DISP_WIN_CLUSTER3, RKG_DISP_WIN_CLUSTER2 }, 2u }, { { RKG_DISP_WIN_CLUSTER3, RKG_DISP_WIN_ESMART2 }, 2u } },
    // 端口 1 = VP1，固件布局下槽 0..3：层 1 是 Cluster、层 2 是 Esmart，与第一个口（CLUSTER3、ESMART2）同构。
    // CLUSTER0 是本口最底那一格（槽 0），它的窗口编号就是 0。
    { { { RKG_DISP_WIN_CLUSTER1, RKG_DISP_WIN_CLUSTER0 }, 2u }, { { RKG_DISP_WIN_CLUSTER0, RKG_DISP_WIN_ESMART0 }, 2u } },
};

// 一口一行的缺省桌面（没有记录、开关也没开时的桌面窗口）。
static const uint32_t RkgDispMpoDeskDefault[RKG_DISP_PORT_COUNT] = {
    RKG_DISP_WIN_ESMART2, RKG_DISP_WIN_ESMART0,
};

// ---- 窗口的总线与读通道号 -------------------------------------------------------------------------------------------
// ESMART0、ESMART1 的值取自"Linux 给 RK3588 八个窗口的分配"表：
// 总线 0，0x0A/0x0B 与 0x0C/0x01 [EXT-VOP]。开发板实测：ESMART2、ESMART3
// 的开机值都是 0x0C/0x0D，同一张表给的是 ESMART2 0x0A/0x0B、ESMART3 0x0C/0x0D
// [EXT-VOP]。ESMART3 与 ESMART2 同总线又同号，池启用时
// 按光标绑定写表第 6 步的 0x0A/0x0B 写 [DSP-SCAN-CURS]。
// CLUSTER0 在总线 0、2/3（归 VP0，目标 2 的桌面窗口用它）[参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/
// rockchip/rockchip_vop2_reg.c:1120-1140 的 Cluster0-win0]。
// CLUSTER1 在总线 0、6/7（DeskCluster bit1 = 1 时它是第二个口的桌面，绑定写表按它写 CTRL2）。
// CLUSTER2 在总线 1、2/3，CLUSTER3 在总线 1、6/7。第一个口换到
// CLUSTER2 后，换窗写表与第 6 步的桌面写表都从这一处取它的读通道号；CLUSTER3 的 6/7 用于
// 第一个口的叠加平面。每条总线上的号互不重复：总线 1 是 CLUSTER2 2/3、CLUSTER3 6/7、ESMART2 0x0C/0x0D、
// ESMART3 0x0A/0x0B [DSP-MPO-POOL]。
// 桌面不写读通道号（它正在取数），表里填它当前的号，供日志与核对用。
typedef struct _RKG_DISP_MPO_CHAN {
  uint32_t Win;
  uint32_t Bus;
  uint32_t YrgbId;
  uint32_t UvId;
} RKG_DISP_MPO_CHAN;

#define RKG_DISP_MPO_CHAN_COUNT 8u

static const RKG_DISP_MPO_CHAN RkgDispMpoChan[RKG_DISP_MPO_CHAN_COUNT] = {
    { RKG_DISP_WIN_CLUSTER0, 0u, 0x02u, 0x03u },
    { RKG_DISP_WIN_CLUSTER1, 0u, 0x06u, 0x07u },
    { RKG_DISP_WIN_CLUSTER2, 1u, 0x02u, 0x03u },
    { RKG_DISP_WIN_CLUSTER3, 1u, 0x06u, 0x07u },
    { RKG_DISP_WIN_ESMART0,  0u, 0x0Au, 0x0Bu },
    { RKG_DISP_WIN_ESMART1,  0u, 0x0Cu, 0x01u },
    { RKG_DISP_WIN_ESMART2,  1u, 0x0Cu, 0x0Du },
    { RKG_DISP_WIN_ESMART3,  1u, 0x0Au, 0x0Bu },
};

// 空结果：池不可用时输出全 0（Port 与 Vp 由调用面按入参先填）。用它清零，免得逐个字段赋值漏掉新字段。
static const RKG_DISP_MPO_POOL RkgDispMpoZeroPool = { 0u };
static const RKG_DISP_MPO_ORDER RkgDispMpoZeroOrder = { 0u };

// ---- 窗口的类别与块内偏移 -------------------------------------------------------------------------------------------
// 池、核对、翻页与完成上报按类别分开两种窗口的寄存器口径。块内偏移：Esmart 的 MST 在 +0x14、使能位在
// REGION0_CTRL（+0x10）bit0；Cluster 的 MST 在 +0x10、使能位在 WIN_CTRL0（+0x00）bit0
// （常量见 dispout_regs.h 的窗口块偏移）[EXT-VOP]。四个 Cluster 窗口（CLUSTER0～3）共用这一套口径：
// CLUSTER0 归 VP0，目标 2（DP）的桌面窗口用它。
uint32_t
RkgDispCalcMpoWinIsCluster (uint32_t Win)
{
  return (Win == RKG_DISP_WIN_CLUSTER0 || Win == RKG_DISP_WIN_CLUSTER1 || Win == RKG_DISP_WIN_CLUSTER2 ||
          Win == RKG_DISP_WIN_CLUSTER3) ? 1u : 0u;
}

uint32_t
RkgDispCalcMpoWinRegs (uint32_t Win, uint32_t *MstOff, uint32_t *CtrlOff)
{
  if (MstOff != NULL) {
    *MstOff = 0u;
  }
  if (CtrlOff != NULL) {
    *CtrlOff = 0u;
  }
  if (MstOff == NULL || CtrlOff == NULL) {
    return 0u;
  }
  if (Win == RKG_DISP_WIN_ESMART0 || Win == RKG_DISP_WIN_ESMART1 || Win == RKG_DISP_WIN_ESMART2 ||
      Win == RKG_DISP_WIN_ESMART3) {
    *MstOff = RKG_DISP_WIN_YRGB_MST_OFF;
    *CtrlOff = RKG_DISP_WIN_REGION0_CTRL_OFF;
    return 1u;
  }
  if (RkgDispCalcMpoWinIsCluster(Win) != 0u) {
    *MstOff = RKG_DISP_MPO_CL_YRGB_MST_OFF;
    *CtrlOff = RKG_DISP_MPO_CL_CTRL0_OFF;
    return 1u;
  }
  return 0u;
}

// ---- 一项窗口 -------------------------------------------------------------------------------------------------------
// 按窗口编号与槽号填一项。混合器由 RkgDispCalcMixer 按槽表现算，返回 RKG_DISP_MIXER_REJ_BOTTOM（窗口在本口首槽、
// zpos 0，不经混合器）时混合器偏移记 0——BottomOk 非 0 才接受这一种（最下面一层叠加窗口可以在本口首槽，例如第一个口的
// 层 2 在槽 4）。1 = 填好，0 = 窗口不在表里、槽表推不出混合器，或没有读通道号。
static uint32_t
RkgDispMpoFillWin (uint32_t Win, uint32_t PortSel, uint32_t LayerSel, uint32_t Vp, uint32_t Slot, uint32_t BottomOk,
                   RKG_DISP_MPO_WIN *Out)
{
  RKG_DISP_LAYER_WIN W;
  RKG_DISP_MIXER     Mix;
  uint32_t           R;

  if (Out == NULL || RkgDispCalcLayerWindow(Win, &W) == 0u) {
    return 0;
  }
  Out->Win = Win;
  Out->Off = W.Offset;
  Out->LayerSelId = W.LayerSelId;
  Out->Slot = Slot;
  Out->MixerOff = 0u;
  Out->Bus = 0u;
  Out->YrgbId = 0u;
  Out->UvId = 0u;
  R = RkgDispCalcMixer(PortSel, LayerSel, Vp, W.LayerSelId, &Mix);
  if (R == RKG_DISP_MIXER_OK) {
    Out->MixerOff = Mix.AlphaOff;
  } else if (R != RKG_DISP_MIXER_REJ_BOTTOM || BottomOk == 0u) {
    return 0;
  }
  return RkgDispCalcMpoWinIds(Win, &Out->Bus, &Out->YrgbId, &Out->UvId);
}

// 窗口的总线号与两个读通道号（表见文件开头）。返回 1 = 表里有；返回 0 = 不在表里，出参清 0。
// 池填窗口项与桌面绑定取 Cluster 的读通道号共用这一处，两处不会各写一份。
uint32_t
RkgDispCalcMpoWinIds (uint32_t Win, uint32_t *Bus, uint32_t *YrgbId, uint32_t *UvId)
{
  uint32_t i;

  if (Bus != NULL) {
    *Bus = 0u;
  }
  if (YrgbId != NULL) {
    *YrgbId = 0u;
  }
  if (UvId != NULL) {
    *UvId = 0u;
  }
  if (Bus == NULL || YrgbId == NULL || UvId == NULL) {
    return 0u;
  }
  for (i = 0u; i < RKG_DISP_MPO_CHAN_COUNT; i++) {
    if (RkgDispMpoChan[i].Win == Win) {
      *Bus = RkgDispMpoChan[i].Bus;
      *YrgbId = RkgDispMpoChan[i].YrgbId;
      *UvId = RkgDispMpoChan[i].UvId;
      return 1u;
    }
  }
  return 0u;
}

uint32_t
RkgDispCalcMpoWinIdOff (uint32_t Win, uint32_t *IdOff)
{
  uint32_t Bus;
  uint32_t Y;
  uint32_t U;

  if (IdOff != NULL) {
    *IdOff = 0u;
  }
  if (IdOff == NULL || RkgDispCalcMpoWinIds(Win, &Bus, &Y, &U) == 0u) {
    return 0u;
  }
  *IdOff = (RkgDispCalcMpoWinIsCluster(Win) != 0u) ? RKG_DISP_MPO_CL_CTRL2_OFF : RKG_DISP_WIN_CTRL1_OFF;
  return 1u;
}

uint32_t
RkgDispCalcMpoWinLiveIds (uint32_t Win, uint32_t IdReg, uint32_t *YrgbId, uint32_t *UvId)
{
  uint32_t Off;

  if (YrgbId != NULL) {
    *YrgbId = 0u;
  }
  if (UvId != NULL) {
    *UvId = 0u;
  }
  if (YrgbId == NULL || UvId == NULL || RkgDispCalcMpoWinIdOff(Win, &Off) == 0u) {
    return 0u;
  }
  if (RkgDispCalcMpoWinIsCluster(Win) != 0u) {
    *YrgbId = IdReg & 0xFu;
    *UvId = (IdReg >> 5u) & 0xFu;
  } else {
    *YrgbId = (IdReg >> RKG_DISP_MPO_READ_YRGB_SHIFT) & 0x1Fu;
    *UvId = (IdReg >> RKG_DISP_MPO_READ_UV_SHIFT) & 0x1Fu;
  }
  return 1u;
}

// ---- 本口的桌面窗口与布局 -------------------------------------------------------------------------------------------
// 桌面按"当前桌面窗口"的记录算：记录是换窗成功之后才写的事实。调用方未传记录（DeskWin = 0）时退回按 DeskCluster
// bit1 推导第二个口，再退回缺省布局。回桌面窗口；*Sel 回布局表的一行，桌面不在表里（记录被写了别的窗口）时返回 NULL，
// 这样的桌面没有配叠加窗口。Port 由调用方保证在范围内。
// 叠加窗口按 CLUSTER0 的归属选两张表（见文件开头的布局表）：归属字段取自入参的 OVL_PORT_SEL，不另传开关。池、层序
// 计划与混合槽划分共用这一处，三处不会各选一张布局。
static uint32_t
RkgDispMpoLayoutOf (uint32_t Port, uint32_t PortSel, uint32_t DeskWin, uint32_t DeskCluster,
                    const RKG_DISP_MPO_PORTSEL **Sel)
{
  const RKG_DISP_MPO_PORTSEL (*Table)[2];
  RKG_DISP_LAYER_WIN          C0;
  uint32_t                    Row;

  *Sel = NULL;
  if (DeskWin == 0u && Port == RKG_DISP_PORT1 && (DeskCluster & RKG_DISP_DESK_CL_VP1) != 0u) {
    DeskWin = RKG_DISP_WIN_CLUSTER1;
  }
  if (DeskWin == 0u) {
    DeskWin = RkgDispMpoDeskDefault[Port];
  }
  if ((Port == RKG_DISP_PORT0 && DeskWin == RKG_DISP_WIN_ESMART2) ||
      (Port == RKG_DISP_PORT1 && DeskWin == RKG_DISP_WIN_ESMART0)) {
    Row = 0u;
  } else if ((Port == RKG_DISP_PORT0 && DeskWin == RKG_DISP_WIN_CLUSTER2) ||
             (Port == RKG_DISP_PORT1 && DeskWin == RKG_DISP_WIN_CLUSTER1)) {
    Row = 1u;
  } else {
    return DeskWin;                            // 桌面不在布局表里：没有配叠加窗口
  }
  // CLUSTER0 归第二个口时用它当第二个口的叠加窗口（槽 0 那一格）；归 VP0 时它不在任何一张布局里。
  Table = RkgDispMpoPortSelVp0;
  if (RkgDispCalcLayerWindow(RKG_DISP_WIN_CLUSTER0, &C0) != 0u &&
      RkgDispCalcLayerOwner(PortSel, C0.PortOffset) == RkgDispPortHw[RKG_DISP_PORT1].Vp) {
    Table = RkgDispMpoPortSelVp1;
  }
  *Sel = &Table[Port][Row];
  return DeskWin;
}

// ---- 本口池的规划 ---------------------------------------------------------------------------------------------------
// 判据三条，全部只读寄存器现值：窗口的归属字段等于本口的 VP、窗口的槽在本口的槽区间里、叠加窗口的槽低于
// 桌面（或上一层叠加）窗口的槽（层 0 在最上）。桌面之后按布局表逐个判叠加窗口，最多两个（三平面布局）；
// 第一个叠加窗口判不过就整口不可用，第二个判不过时第一个照报（Planes = 2、State 仍是 OK，原因写 OVER2 那组）；
// 布局本身没有第二个叠加窗口时（CLUSTER0 归 VP0 的第二个口）也报两个平面，原因写
// RKG_DISP_MPO_R_NO_OVER2；CLUSTER0 归第二个口时它的布局有四格，这一条不会出现。
// 任何一条不成立都不改层序与归属，一个寄存器都不写 [DSP-MPO-POOL]。
// 检查顺序：端口号 → 开关 → 桌面 → 源接两个目标 → 硬件光标 → 叠加。前两条不需要读槽表：端口号越界时
// 取不到端口表项，开关关着时不看布局。源接两个目标时第二个口的叠加窗口不报（见下面那一处）。
// 这里只排池、回结论；State 由下面的 RkgDispCalcMpoPool 按回值统一填好。
static uint32_t
RkgDispMpoPoolFill (const RKG_DISP_MPO_POOL_IN *In, RKG_DISP_MPO_POOL *Out)
{
  const RKG_DISP_MPO_PORTSEL *Sel;
  RKG_DISP_LAYER_WIN         W;
  uint32_t                   First = 0u;
  uint32_t                   Last = 0u;
  uint32_t                   Slot = 0u;
  uint32_t                   DualTarget;
  uint32_t                   Range;
  uint32_t                   DeskWin;
  uint32_t                   OverWin;
  uint32_t                   CursorWin;
  uint32_t                   J;

  if (Out == NULL) {
    return RKG_DISP_MPO_POOL_OFF;
  }
  *Out = RkgDispMpoZeroPool;
  if (In == NULL) {
    Out->Reason = RKG_DISP_MPO_R_PARAM;
    return RKG_DISP_MPO_POOL_OFF;
  }
  Out->Port = In->Port;
  if (In->Port >= RKG_DISP_PORT_COUNT) {
    Out->Reason = RKG_DISP_MPO_R_PORT;
    return RKG_DISP_MPO_POOL_OFF;
  }
  Out->Vp = RkgDispPortHw[In->Port].Vp;
  if (In->Mpo == 0u) {
    Out->Reason = RKG_DISP_MPO_R_SWITCH;
    return RKG_DISP_MPO_POOL_OFF;
  }
  // 源接两个目标（复制）：同一个源的叠加窗口只有一组，第二个口只报桌面一个平面——桌面仍然算，叠加不报。
  // 第一个口仍然算（它的池就是源的池）。
  DualTarget = ((In->DualTarget != 0u) && (In->Port != RKG_DISP_PORT0)) ? 1u : 0u;
  // 桌面按"当前桌面窗口"的记录算：记录是换窗成功之后才写的事实。调用方未传记录时
  // 退回按 DeskCluster bit1 推导，再退回缺省布局。叠加窗口那两格按 CLUSTER0 的归属选表。
  DeskWin = RkgDispMpoLayoutOf(In->Port, In->PortSel, In->DeskWin, In->DeskCluster, &Sel);

  // ---- 桌面窗口 ----
  if (RkgDispCalcLayerWindow(DeskWin, &W) == 0u) {
    Out->Reason = RKG_DISP_MPO_R_PARAM;
    return RKG_DISP_MPO_POOL_OFF;
  }
  // 槽区间先算：归属失败时日志也要写它，先算不影响原因优先级
  Range = RkgDispCalcLayerSlotRange(In->PortSel, In->Port, &First, &Last);
  Out->FirstSlot = First;
  Out->LastSlot = Last;
  Out->Owner = RkgDispCalcLayerOwner(In->PortSel, W.PortOffset);
  if (Out->Owner != Out->Vp) {
    Out->Reason = RKG_DISP_MPO_R_DESK_OWNER;
    return RKG_DISP_MPO_POOL_OFF;
  }
  if (Range != 1u || RkgDispCalcLayerFindSlot(In->LayerSel, First, Last, W.LayerSelId, &Slot) == 0u) {
    Out->Reason = RKG_DISP_MPO_R_DESK_SLOT;
    return RKG_DISP_MPO_POOL_OFF;
  }
  if (RkgDispMpoFillWin(DeskWin, In->PortSel, In->LayerSel, Out->Vp, Slot, 1u, &Out->Desktop) == 0u) {
    Out->Reason = RKG_DISP_MPO_R_DESK_MIXER;
    return RKG_DISP_MPO_POOL_OFF;
  }
  Out->Planes = 1u;
  if (DualTarget != 0u) {
    Out->Reason = RKG_DISP_MPO_R_DUAL_TARGET;
    return RKG_DISP_MPO_POOL_DESKTOP;
  }
  if (Sel == NULL) {
    Out->Reason = RKG_DISP_MPO_R_OK;
    return RKG_DISP_MPO_POOL_DESKTOP;
  }

  // ---- 硬件光标占着本口的光标窗口（第一个口 ESMART3、第二个口 ESMART1）：布局里的这一格不报 ----
  // 光标窗口在本口最上面一格，四张布局的叠加窗口都在桌面之下，不会是它；这一条只防布局表被改错。
  CursorWin = (In->HwCursor != 0u) ? RkgDispCalcCursorWindowOf(In->Port) : 0u;
  if (CursorWin != 0u && Sel->Over[0] == CursorWin) {
    Out->Reason = RKG_DISP_MPO_R_CURSOR;
    return RKG_DISP_MPO_POOL_DESKTOP;
  }

  // ---- 叠加窗口，最多两个，自上而下（层 1 在桌面之下，层 2 在层 1 之下） ----
  // 个数取布局表的 NOver：不能拿窗口编号 0 当“没有窗口”，CLUSTER0 的编号就是 0。
  for (J = 0u; J < Sel->NOver; J++) {
    RKG_DISP_MPO_WIN *Item = (J == 0u) ? &Out->Overlay : &Out->Overlay2;
    uint32_t          Over2 = (J == 1u) ? 1u : 0u;

    OverWin = Sel->Over[J];
    if (CursorWin != 0u && OverWin == CursorWin) {
      break;                                     // 这一格归硬件光标（只防布局表被改错）
    }
    if (RkgDispCalcLayerWindow(OverWin, &W) == 0u) {
      Out->Reason = RKG_DISP_MPO_R_PARAM;
      return RKG_DISP_MPO_POOL_OFF;
    }
    Out->Owner = RkgDispCalcLayerOwner(In->PortSel, W.PortOffset);
    if (Out->Owner != Out->Vp) {
      Out->Reason = Over2 ? RKG_DISP_MPO_R_OVER2_OWNER : RKG_DISP_MPO_R_OVER_OWNER;
      return Over2 ? RKG_DISP_MPO_POOL_OK : RKG_DISP_MPO_POOL_OFF;
    }
    if (RkgDispCalcLayerFindSlot(In->LayerSel, First, Last, W.LayerSelId, &Slot) == 0u) {
      Out->Reason = Over2 ? RKG_DISP_MPO_R_OVER2_SLOT : RKG_DISP_MPO_R_OVER_SLOT;
      return Over2 ? RKG_DISP_MPO_POOL_OK : RKG_DISP_MPO_POOL_OFF;
    }
    if (Slot >= ((J == 0u) ? Out->Desktop.Slot : Out->Overlay.Slot)) {
      // 槽号小的在下：层号大的叠加窗口要在层号小的之下。槽不低于桌面（或上一层叠加）时上下次序与系统交来的层号
      // 相反，叠加平面会盖住桌面上本该压在它上面的内容
      Out->Reason = Over2 ? RKG_DISP_MPO_R_OVER2_ORDER : RKG_DISP_MPO_R_OVER_ORDER;
      return Over2 ? RKG_DISP_MPO_POOL_OK : RKG_DISP_MPO_POOL_OFF;
    }
    if (RkgDispMpoFillWin(OverWin, In->PortSel, In->LayerSel, Out->Vp, Slot, 1u, Item) == 0u) {
      Out->Reason = Over2 ? RKG_DISP_MPO_R_OVER2_MIXER : RKG_DISP_MPO_R_OVER_MIXER;
      return Over2 ? RKG_DISP_MPO_POOL_OK : RKG_DISP_MPO_POOL_OFF;
    }
    Out->Planes = J + 2u;
  }
  if (Sel->NOver < 2u) {
    // 这张布局没有层 2（CLUSTER0 归 VP0 时的第二个口）：两个平面照报，原因写明少一层的缘故
    Out->Reason = RKG_DISP_MPO_R_NO_OVER2;
    return RKG_DISP_MPO_POOL_OK;
  }
  Out->Reason = RKG_DISP_MPO_R_OK;
  return RKG_DISP_MPO_POOL_OK;
}

// 本口池的规划：Out 一定填好（State、Reason、Planes 与两个窗口）。State 就是回值，调用方的日志按它写结论，
// 不另取一遍别的值。
uint32_t
RkgDispCalcMpoPool (const RKG_DISP_MPO_POOL_IN *In, RKG_DISP_MPO_POOL *Out)
{
  uint32_t State;

  State = RkgDispMpoPoolFill(In, Out);
  if (Out != NULL) {
    Out->State = State;
  }
  return State;
}

// 上面原因码的固定英文说明（日志与诊断用）。不认识的值返回 "unknown"。
const char *
RkgDispCalcMpoPoolName (uint32_t Reason)
{
  switch (Reason) {
    case RKG_DISP_MPO_R_OK:
      return "ok";
    case RKG_DISP_MPO_R_PARAM:
      return "bad parameter";
    case RKG_DISP_MPO_R_SWITCH:
      return "the Mpo switch is 0";
    case RKG_DISP_MPO_R_PORT:
      return "port number out of range";
    case RKG_DISP_MPO_R_DUAL_TARGET:
      return "one source feeds both targets: the second port reports the desktop plane only";
    case RKG_DISP_MPO_R_DESK_OWNER:
      return "the desktop window is not owned by this port";
    case RKG_DISP_MPO_R_DESK_SLOT:
      return "the desktop window is not in this port's slot range";
    case RKG_DISP_MPO_R_DESK_MIXER:
      return "the slot table gives no mixer for the desktop window";
    case RKG_DISP_MPO_R_OVER_OWNER:
      return "the overlay window is not owned by this port";
    case RKG_DISP_MPO_R_OVER_SLOT:
      return "the overlay window is not in this port's slot range";
    case RKG_DISP_MPO_R_OVER_ORDER:
      return "the overlay window is not below the desktop window (layer 0 is the top plane)";
    case RKG_DISP_MPO_R_OVER_MIXER:
      return "the slot table gives no mixer for the overlay window";
    case RKG_DISP_MPO_R_CURSOR:
      return "the hardware cursor occupies this port's cursor window (esmart3 on port 0, esmart1 on port 1): no overlay plane";
    case RKG_DISP_MPO_R_OVER2_OWNER:
      return "the second overlay window is not owned by this port";
    case RKG_DISP_MPO_R_OVER2_SLOT:
      return "the second overlay window is not in this port's slot range";
    case RKG_DISP_MPO_R_OVER2_ORDER:
      return "the second overlay window is not below the first one";
    case RKG_DISP_MPO_R_OVER2_MIXER:
      return "the slot table gives no mixer for the second overlay window";
    case RKG_DISP_MPO_R_NO_OVER2:
      return "this layout has no second overlay window: the slot below the first overlay holds cluster0, which belongs "
             "to vp0";
    default:
      return "unknown";
  }
}

// ---- 本口的层序计划 -------------------------------------------------------------------------------------------------
// 按布局把本口槽区间自上而下排成：光标窗口、桌面窗口、层 1 的叠加窗口、层 2 的叠加窗口（规则见 dispout_mpo.h）。
// 布局有几格排几格：第二个口在 CLUSTER0 归它时也是四格，归 VP0 时三格。
// 做法照 Linux rk3568_vop2_setup_layer_mixer：把窗口放到目标槽时，目标槽上现有的窗口换到这个窗口腾出的槽，一个窗口
// 不会被两个槽同时选中 [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:2260-2268]。只动本口槽区间里的 4 位一格，
// 区间外（别的口）的位逐位保持原值。port mux 与归属不改：布局里的窗口都要已在本口的槽区间里。
uint32_t
RkgDispCalcMpoLayerOrder (const RKG_DISP_MPO_ORDER_IN *In, RKG_DISP_MPO_ORDER *Out)
{
  const RKG_DISP_MPO_PORTSEL *Sel;
  RKG_DISP_LAYER_WIN          W;
  uint32_t                    Chain[RKG_DISP_MPO_ORDER_MAX];
  uint32_t                    First = 0u;
  uint32_t                    Last = 0u;
  uint32_t                    Sel4;
  uint32_t                    Target;
  uint32_t                    Cur;
  uint32_t                    Id;
  uint32_t                    Other;
  uint32_t                    K;
  uint32_t                    N;

  if (Out == NULL) {
    return RKG_DISP_MPO_ORD_PARAM;
  }
  *Out = RkgDispMpoZeroOrder;
  if (In == NULL || In->Port >= RKG_DISP_PORT_COUNT) {
    Out->Result = RKG_DISP_MPO_ORD_PARAM;
    return Out->Result;
  }
  Sel4 = In->LayerSel;
  Out->NewLayerSel = In->LayerSel;
  Out->DeskWin = RkgDispMpoLayoutOf(In->Port, In->PortSel, In->DeskWin, In->DeskCluster, &Sel);
  N = 0u;
  Chain[N++] = RkgDispCalcCursorWindowOf(In->Port);
  Chain[N++] = Out->DeskWin;
  if (Sel != NULL) {
    for (K = 0u; K < Sel->NOver; K++) {
      Chain[N++] = Sel->Over[K];
    }
  }
  if (RkgDispCalcLayerSlotRange(In->PortSel, In->Port, &First, &Last) != 1u) {
    Out->Result = RKG_DISP_MPO_ORD_RANGE;
    return Out->Result;
  }
  Out->FirstSlot = First;
  Out->LastSlot = Last;
  if (Last + 1u < First + N) {
    Out->Result = RKG_DISP_MPO_ORD_FULL;              // 本口的槽不够排下这张布局
    return Out->Result;
  }
  for (K = 0u; K < N; K++) {
    Target = Last - K;
    if (RkgDispCalcLayerWindow(Chain[K], &W) == 0u) {
      Out->Result = RKG_DISP_MPO_ORD_PARAM;
      Out->BadWin = Chain[K];
      return Out->Result;
    }
    if (RkgDispCalcLayerFindSlot(Sel4, First, Last, W.LayerSelId, &Cur) == 0u) {
      Out->Result = RKG_DISP_MPO_ORD_NOT_IN_RANGE;    // 窗口不在本口的槽区间里：要改 port mux 或归属，这里不做
      Out->BadWin = Chain[K];
      return Out->Result;
    }
    if (Cur != Target) {
      Id = (Sel4 >> (4u * Target)) & 0xFu;
      Other = Sel4 & ~((0xFu << (4u * Target)) | (0xFu << (4u * Cur)));
      Sel4 = Other | (W.LayerSelId << (4u * Target)) | (Id << (4u * Cur));
    }
    Out->Win[K] = Chain[K];
    Out->Slot[K] = Target;
  }
  Out->Count = N;
  Out->NewLayerSel = Sel4;
  Out->Changed = (Sel4 != In->LayerSel) ? 1u : 0u;
  Out->Result = RKG_DISP_MPO_ORD_OK;
  return Out->Result;
}

// ---- 混合槽划分与 CLUSTER0 的归属 ------------------------------------------------------------------------------------
// 目标 2（DP）用 VP0 与 CLUSTER0，VP0 至少要一个混合槽 [DPA-OUT-TGT-SET]。两个方向都由本函数算出：
//
//   目标 2 在已提交拓扑：VP0 槽 0、VP1 槽 1～3、VP2 槽 4～7，CLUSTER0 归 VP0（目标 2 的桌面窗口用它）；层序里
//   CLUSTER0 放到槽 0，不在槽 0 时与槽 0 的窗口对调（做法同同文件的 :2260-2268）。
//   目标 2 不在：VP0 没有槽（mux 8）、VP1 槽 0～3、VP2 槽 4～7，CLUSTER0 归第二个口，作它的第二个叠加窗口；
//   层序按第二个口当前桌面的四格布局排（与 RkgDispCalcMpoLayerOrder 同一套规则），槽区间取新写的 port mux。
//
// port mux 按厂商内核的编码写"到本 VP 为止累计的层数减 1"（VP0 0、VP1 3、VP2 7），RK3588 的 VP3 固定 7
// [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c:2164-2184]。
// 两个方向只有 VP0 的 port mux 与 CLUSTER0 的归属字段不同，其余位逐位保持入参的值：VP1 的 mux 两种都是 3，
// 第二个口的背景延迟因此不变；别的窗口的归属不动——窗口挪到别的 VP 要连窗口配置一起改，这里不做。
// 目标 2 在拓扑时层序里没有 CLUSTER0（八个槽都不带它的 LayerSelId）时层序不动：槽 0 现在放着别的窗口，清掉它
// 那个窗口就没了；这时只有 port mux 与归属要写，Out->OrderMissing 置 1，由调用方写一行 W。
// 值在显示上下文建立时与目标 2 进出拓扑时写（RkgDispVpSlotsSplitApply、CLUSTER0 的搬口，driver/dispout_vop2.c）。
uint32_t
RkgDispCalcMpoSlotSplit (const RKG_DISP_MPO_SPLIT_IN *In, RKG_DISP_MPO_SLOT_SPLIT *Out)
{
  RKG_DISP_MPO_ORDER_IN Oi;
  RKG_DISP_MPO_ORDER    O;
  RKG_DISP_LAYER_WIN    W;
  uint32_t              LayerSel;
  uint32_t              PortSel;
  uint32_t              NoTopology;
  uint32_t              MuxMask;
  uint32_t              OwnerMask;
  uint32_t              Slots[RKG_DISP_LAYER_SLOT_COUNT];
  uint32_t              Slot;
  uint32_t              S;

  if (Out == NULL) {
    return 0u;
  }
  Out->NewLayerSel = (In != NULL) ? In->LayerSel : 0u;
  Out->NewPortSel = (In != NULL) ? In->PortSel : 0u;
  Out->Changed = 0u;
  Out->Vp0Mux = RKG_DISP_LAYER_MUX_NONE;
  Out->OrderMissing = 0u;
  Out->OrderResult = RKG_DISP_MPO_ORD_OK;
  Out->NoTopology = 0u;
  if (In == NULL) {
    return 0u;
  }
  LayerSel = In->LayerSel;
  PortSel = In->PortSel;
  Out->Vp0Mux = (PortSel >> RKG_DISP_VOP2_OVL_PORT_MUX_SHIFT(RKG_DISP_VP0)) & RKG_DISP_VOP2_OVL_PORT_MUX_MASK;
  // 目标 2 在不在已提交拓扑由调用方判好传进来；开关 DpPort 为 0 表示目标 2 永远不进拓扑，同样按"不在"算。
  NoTopology = ((In->NoTopology != 0u) || (In->DpPort == 0u)) ? 1u : 0u;
  Out->NoTopology = NoTopology;
  if (RkgDispCalcLayerWindow(RKG_DISP_WIN_CLUSTER0, &W) == 0u) {
    return 0u;                                 // 窗口表里没有 CLUSTER0：按原值处理，不去猜
  }
  // port mux：目标 2 在时 VP0 0、不在时 VP0 没有槽（8）；VP1 3、VP2 7、VP3 7 两种方向相同。
  // CLUSTER0 的归属：目标 2 在时 VP0，不在时第二个口；其余窗口与其它位的原值不动。
  MuxMask = (RKG_DISP_VOP2_OVL_PORT_MUX_MASK << RKG_DISP_VOP2_OVL_PORT_MUX_SHIFT(0u)) |
            (RKG_DISP_VOP2_OVL_PORT_MUX_MASK << RKG_DISP_VOP2_OVL_PORT_MUX_SHIFT(1u)) |
            (RKG_DISP_VOP2_OVL_PORT_MUX_MASK << RKG_DISP_VOP2_OVL_PORT_MUX_SHIFT(2u)) |
            (RKG_DISP_VOP2_OVL_PORT_MUX_MASK << RKG_DISP_VOP2_OVL_PORT_MUX_SHIFT(3u));
  OwnerMask = RKG_DISP_VOP2_OVL_PORT_OWNER_MASK << RKG_DISP_VOP2_OVL_PORT_OWNER_SHIFT(W.PortOffset);
  Out->NewPortSel = (PortSel & ~(MuxMask | OwnerMask)) |
                    (((NoTopology != 0u) ? RKG_DISP_LAYER_MUX_NONE : 0u)
                     << RKG_DISP_VOP2_OVL_PORT_MUX_SHIFT(0u)) |     // VP0：目标 2 在时 1 层、槽 0；不在时没有层
                    (3u << RKG_DISP_VOP2_OVL_PORT_MUX_SHIFT(1u)) |   // VP1：3 层，槽 0～3（固件布局）或 1～3
                    (7u << RKG_DISP_VOP2_OVL_PORT_MUX_SHIFT(2u)) |   // VP2：4 层，槽 4～7
                    (7u << RKG_DISP_VOP2_OVL_PORT_MUX_SHIFT(3u)) |   // VP3：RK3588 固定 7
                    (((NoTopology != 0u) ? RkgDispPortHw[RKG_DISP_PORT1].Vp : 0u)
                     << RKG_DISP_VOP2_OVL_PORT_OWNER_SHIFT(W.PortOffset));
  if (NoTopology != 0u) {
    // 层序：按第二个口当前桌面的四格布局排。槽区间取新写的 port mux（VP1 占槽 0～3），不取入参的现值：
    // 从"目标 2 在"的 1～3 变回来时，四格只有按 0～3 才排得下。
    Oi.LayerSel = LayerSel;
    Oi.PortSel = Out->NewPortSel;
    Oi.Port = RKG_DISP_PORT1;
    Oi.DeskWin = In->DeskWin;
    Oi.DeskCluster = In->DeskCluster;
    Out->OrderResult = RkgDispCalcMpoLayerOrder(&Oi, &O);
    if (Out->OrderResult == RKG_DISP_MPO_ORD_OK) {
      Out->NewLayerSel = O.NewLayerSel;
    }
    // 层序排不出来（桌面记录是表外的窗口、槽不够等）：层序一格不改，port mux 与归属照写，由调用方写一行 W。
  } else {
    // 层序：CLUSTER0 放到槽 0。它已在槽 0 时层序不变；不在时与槽 0 现在的窗口对调，一个窗口不会被两个槽同时选中。
    for (S = 0u; S < RKG_DISP_LAYER_SLOT_COUNT; S++) {
      Slots[S] = (LayerSel >> RKG_DISP_VOP2_OVL_LAYER_SLOT_SHIFT(S)) & RKG_DISP_VOP2_OVL_LAYER_SLOT_MASK;
      if (Slots[S] == W.LayerSelId) {
        break;
      }
    }
    Slot = S;                                  // == RKG_DISP_LAYER_SLOT_COUNT 表示层序里没有 CLUSTER0
    if (Slot == RKG_DISP_LAYER_SLOT_COUNT) {
      Out->OrderMissing = 1u;                  // 层序里没有它：不动层序，只写 port mux 与归属
      Out->OrderResult = RKG_DISP_MPO_ORD_NOT_IN_RANGE;
    } else if (Slot != 0u) {
      Out->NewLayerSel = LayerSel & ~(RKG_DISP_VOP2_OVL_LAYER_SLOT_MASK << RKG_DISP_VOP2_OVL_LAYER_SLOT_SHIFT(0u));
      Out->NewLayerSel |= W.LayerSelId << RKG_DISP_VOP2_OVL_LAYER_SLOT_SHIFT(0u);
      Out->NewLayerSel &= ~(RKG_DISP_VOP2_OVL_LAYER_SLOT_MASK << RKG_DISP_VOP2_OVL_LAYER_SLOT_SHIFT(Slot));
      Out->NewLayerSel |= Slots[0] << RKG_DISP_VOP2_OVL_LAYER_SLOT_SHIFT(Slot);
    }
  }
  Out->Changed = ((Out->NewLayerSel != LayerSel) || (Out->NewPortSel != PortSel)) ? 1u : 0u;
  return 1u;
}

// 池按哪两笔算：NoTopology 为 1（目标 2 不在已提交拓扑）时两笔取划分函数的结果，以入参的两个现值为底；为 0 时两笔
// 原样，能力查询、核对与翻页按现值算。qai 的回答（应用的可显示缓冲能不能按 AFBC 建）取前一种：用户态在打开适配器时
// 读一次，答案不能随拓扑变，见 RKG_DISP_MPO_POOL_REGS 的注释。
uint32_t
RkgDispCalcMpoPoolRegs (const RKG_DISP_MPO_SPLIT_IN *In, RKG_DISP_MPO_POOL_REGS *Out)
{
  RKG_DISP_MPO_SLOT_SPLIT Split;

  if (Out == NULL) {
    return 0u;
  }
  Out->LayerSel = (In != NULL) ? In->LayerSel : 0u;
  Out->PortSel = (In != NULL) ? In->PortSel : 0u;
  Out->NoTopology = 0u;
  Out->OrderResult = RKG_DISP_MPO_ORD_OK;
  if (In == NULL) {
    return 0u;
  }
  if (In->NoTopology == 0u) {
    return 1u;                                 // 目标 2 在已提交拓扑：池按现值算
  }
  if (RkgDispCalcMpoSlotSplit(In, &Split) == 0u) {
    return 0u;                                 // 窗口表里没有 CLUSTER0：按现值算，不去猜
  }
  Out->LayerSel = Split.NewLayerSel;
  Out->PortSel = Split.NewPortSel;
  Out->NoTopology = Split.NoTopology;          // 入参 NoTopology 或开关 DpPort 为 0
  Out->OrderResult = Split.OrderResult;
  return 1u;
}

const char *
RkgDispCalcMpoLayerOrderName (uint32_t Result)
{
  switch (Result) {
    case RKG_DISP_MPO_ORD_OK:
      return "ok";
    case RKG_DISP_MPO_ORD_PARAM:
      return "bad parameter or a window that is not in the window table";
    case RKG_DISP_MPO_ORD_RANGE:
      return "the port mux of OVL_PORT_SEL gives this port no slot range";
    case RKG_DISP_MPO_ORD_FULL:
      return "this port has fewer slots than the cursor, the desktop and the overlay windows need";
    case RKG_DISP_MPO_ORD_NOT_IN_RANGE:
      return "a window of the layout is not in this port's slot range (the port mux or the owner would have to change)";
    default:
      return "unknown";
  }
}

// =====================================================================================================================
// 源与端口的对应
// =====================================================================================================================
// 源号与端口号不一定相同：目标 t 的扫描寄存器写在本口的 VPt/ESMART 上，源可以在两个目标之间任意配对。
// 开发板实测：两台显示器扩展时，第一个口（端口 0）由源 1 输入。能力查询与核对收到的 VidPnSourceId 要先换成
// 端口号，否则源 1 会按第二个口的池回答。先看 Tgt[].Feed；Feed 全不匹配时用 Src[].TargetMask，取它的第一个目标。
uint32_t
RkgDispCalcMpoSourcePort (const RKG_DISP_MPO_SRC_PORT_IN *In, RKG_DISP_MPO_SRC_PORT *Out)
{
  uint32_t Port;

  if (Out == NULL) {
    return RKG_DISP_MPO_SRC_PORT_NOPORT;
  }
  Out->Port = RKG_DISP_MPO_PORT_NONE;
  Out->Reason = RKG_DISP_MPO_SRC_PORT_NOPORT;
  Out->FromFeed = 0u;
  if (In == NULL) {
    return Out->Reason;
  }
  if (In->Source >= RKG_DISP_MPO_SRC_COUNT) {
    Out->Reason = RKG_DISP_MPO_SRC_PORT_SOURCE;
    return Out->Reason;
  }
  // 复制时两个目标都为同一个源提供画面：从端口 0 起扫，取到的就是第一个口。
  for (Port = 0u; Port < RKG_DISP_PORT_COUNT; Port++) {
    if (In->Feed[Port] == In->Source) {
      Out->Port = Port;
      Out->Reason = RKG_DISP_MPO_SRC_PORT_OK;
      Out->FromFeed = 1u;
      return Out->Reason;
    }
  }
  // 最后的处理：Commit 记下的目标位图。两个位都置（复制）时最低的位仍是第一个口。
  // 执行到这里说明拓扑记录里没有这个源输入任何口：位图可能是上一次提交留下的，端口只能算猜的。
  for (Port = 0u; Port < RKG_DISP_PORT_COUNT; Port++) {
    if ((In->TargetMask & RKG_DISP_PORT_BIT(Port)) != 0u) {
      Out->Port = Port;
      Out->Reason = RKG_DISP_MPO_SRC_PORT_OK;
      return Out->Reason;
    }
  }
  return Out->Reason;
}

const char *
RkgDispCalcMpoSourcePortName (uint32_t Reason)
{
  switch (Reason) {
    case RKG_DISP_MPO_SRC_PORT_OK:
      return "ok";
    case RKG_DISP_MPO_SRC_PORT_SOURCE:
      return "source number out of range";
    case RKG_DISP_MPO_SRC_PORT_NOPORT:
      return "no target feeds this source";
    default:
      return "unknown";
  }
}

// 开关归一成三档：2 是探测档；其它非 0 值按 1 处理（能力与核对都按池），启动日志仍写原值。
uint32_t
RkgDispCalcMpoMode (uint32_t Mpo)
{
  if (Mpo == RKG_DISP_MPO_MODE_PROBE) {
    return RKG_DISP_MPO_MODE_PROBE;
  }
  return (Mpo != 0u) ? RKG_DISP_MPO_MODE_POOL : RKG_DISP_MPO_MODE_OFF;
}

// 一档的平面数上限：
//   0：能力与核对都只放桌面一个平面，与不开叠加时逐项相同；
//   1：能力与核对都按池（池不可用时是 0）；
//   2：能力按池，核对只放行一个平面；探测档上来两个以上平面一律拒，日志原因写 "probe mode"。
void
RkgDispCalcMpoLimits (uint32_t Mode, uint32_t PoolPlanes, RKG_DISP_MPO_LIMITS *Out)
{
  if (Out == NULL) {
    return;
  }
  Out->CapsPlanes = 1u;
  Out->CheckPlanes = 1u;
  Out->ProbeReject = 0u;
  switch (RkgDispCalcMpoMode(Mode)) {
    case RKG_DISP_MPO_MODE_PROBE:
      Out->CapsPlanes = PoolPlanes;
      Out->ProbeReject = 1u;
      break;
    case RKG_DISP_MPO_MODE_POOL:
      Out->CapsPlanes = PoolPlanes;
      Out->CheckPlanes = PoolPlanes;
      break;
    default:
      break;   // OFF：每源一个平面
  }
}

// DeskCluster 的缺省跟着 Mpo 的档（理由见 dispout_mpo.h）。只有按池那一档换窗：两个口各要两个叠加窗口。
uint32_t
RkgDispCalcDeskClusterDefault (uint32_t Mpo)
{
  if (RkgDispCalcMpoMode(Mpo) == RKG_DISP_MPO_MODE_POOL) {
    return RKG_DISP_DESK_CL_VP0 | RKG_DISP_DESK_CL_VP1;
  }
  return 0u;
}

// 适配器能力里的多平面两项（判据见 dispout_mpo.h）。3.2 起 DDisplay 先核对、再经第 3 版入口翻页，只报桌面一个平面也够：
// dxgkrnl 的核对要求每个平面的层号小于 MaxOverlayPlanes，第 3 版呈现要求平面数不超过它，单平面、层 0 两条都满足。
uint32_t
RkgDispCalcMpoDriverCaps (uint32_t DdiLevel, uint32_t Mpo, uint32_t PoolPort0, uint32_t PoolPort1,
                          RKG_DISP_MPO_DRVCAPS *Out)
{
  uint32_t Max = (PoolPort0 > PoolPort1) ? PoolPort0 : PoolPort1;

  if (Out == NULL) {
    return 0u;
  }
  Out->Support = 0u;
  Out->MaxPlanes = 0u;
  Out->Reason = RKG_DISP_MPO_DC_OFF;
  if (Mpo != 0u && Max >= 2u) {
    Out->Support = 1u;
    Out->MaxPlanes = (Max > RKG_DISP_MPO_MAX_PLANES) ? RKG_DISP_MPO_MAX_PLANES : Max;
    Out->Reason = RKG_DISP_MPO_DC_POOL;
  } else if (DdiLevel >= 32u) {
    Out->Support = 1u;
    Out->MaxPlanes = 1u;
    Out->Reason = RKG_DISP_MPO_DC_PRIMARY;
  }
  return Out->Support;
}

// 合成后参数是否恒等（判据见 dispout_mpo.h）。
uint32_t
RkgDispCalcMpoPostCompIdentity (const RKG_DISP_MPO_POSTCOMP_IN *In)
{
  if (In == NULL) {
    return 0u;
  }
  if (In->Flags != 0u) {
    return 0u;                                    // 垂直或水平翻转
  }
  if (In->Rotation != 0u && In->Rotation != RKG_DISP_MPO_ROT_IDENTITY) {
    return 0u;
  }
  if (In->SrcLeft != In->DstLeft || In->SrcTop != In->DstTop || In->SrcRight != In->DstRight ||
      In->SrcBottom != In->DstBottom) {
    return 0u;                                    // 缩放或平移
  }
  if (In->SrcLeft != 0 || In->SrcTop != 0 || In->SrcRight <= 0 || In->SrcBottom <= 0) {
    return 0u;                                    // 不从原点起，或是空矩形
  }
  if (In->ModeWidth != 0u && In->ModeHeight != 0u &&
      ((uint32_t)In->SrcRight != In->ModeWidth || (uint32_t)In->SrcBottom != In->ModeHeight)) {
    return 0u;                                    // 只占模式的一块：不是恒等，交给折算判定
  }
  return 1u;
}

// ---- 合成后参数折算进各平面（定义与判序见 dispout_mpo.h） ----------------------------------------------------------
// 倍率按 1/1000 向下取整；超过 32 位时饱和。宽高不为正时返回 0。
static uint32_t
RkgDispMpoPcMilli (int64_t T, int64_t S)
{
  int64_t Milli;

  if (T <= 0 || S <= 0) {
    return 0u;
  }
  Milli = (T * 1000) / S;
  return (Milli > 0xFFFFFFFFll) ? 0xFFFFFFFFu : (uint32_t)Milli;
}

static uint32_t
RkgDispMpoPcJudgeSet (RKG_DISP_MPO_POSTCOMP_JUDGE *Out, uint32_t Result, uint32_t Value)
{
  Out->Result = Result;
  Out->Value = Value;
  return Result;
}

uint32_t
RkgDispCalcMpoPostCompJudge (const RKG_DISP_MPO_POSTCOMP_IN *In, RKG_DISP_MPO_POSTCOMP_JUDGE *Out)
{
  static const RKG_DISP_MPO_POSTCOMP_JUDGE Zero = { 0u };
  int64_t                                  Sw;
  int64_t                                  Sh;
  int64_t                                  Tw;
  int64_t                                  Th;

  if (Out == NULL) {
    return RKG_DISP_MPO_PCJ_PARAM;
  }
  *Out = Zero;
  if (In == NULL) {
    return RkgDispMpoPcJudgeSet(Out, RKG_DISP_MPO_PCJ_PARAM, 0u);
  }
  Sw = (int64_t)In->SrcRight - In->SrcLeft;
  Sh = (int64_t)In->SrcBottom - In->SrcTop;
  Tw = (int64_t)In->DstRight - In->DstLeft;
  Th = (int64_t)In->DstBottom - In->DstTop;
  Out->ScaleXMilli = RkgDispMpoPcMilli(Tw, Sw);
  Out->ScaleYMilli = RkgDispMpoPcMilli(Th, Sh);
  if (In->Flags != 0u) {
    return RkgDispMpoPcJudgeSet(Out, RKG_DISP_MPO_PCJ_FLIP, In->Flags);
  }
  if (In->Rotation != 0u && In->Rotation != RKG_DISP_MPO_ROT_IDENTITY) {
    return RkgDispMpoPcJudgeSet(Out, RKG_DISP_MPO_PCJ_ROTATION, In->Rotation);
  }
  if (Sw <= 0) {
    return RkgDispMpoPcJudgeSet(Out, RKG_DISP_MPO_PCJ_SRC_EMPTY, (uint32_t)In->SrcRight);
  }
  if (Sh <= 0) {
    return RkgDispMpoPcJudgeSet(Out, RKG_DISP_MPO_PCJ_SRC_EMPTY, (uint32_t)In->SrcBottom);
  }
  if (Tw <= 0) {
    return RkgDispMpoPcJudgeSet(Out, RKG_DISP_MPO_PCJ_DST_EMPTY, (uint32_t)In->DstRight);
  }
  if (Th <= 0) {
    return RkgDispMpoPcJudgeSet(Out, RKG_DISP_MPO_PCJ_DST_EMPTY, (uint32_t)In->DstBottom);
  }
  if (In->ModeWidth != 0u && In->ModeHeight != 0u) {
    if (In->DstLeft < 0) {
      return RkgDispMpoPcJudgeSet(Out, RKG_DISP_MPO_PCJ_DST_MODE, (uint32_t)In->DstLeft);
    }
    if ((int64_t)In->DstRight > (int64_t)In->ModeWidth) {
      return RkgDispMpoPcJudgeSet(Out, RKG_DISP_MPO_PCJ_DST_MODE, (uint32_t)In->DstRight);
    }
    if (In->DstTop < 0) {
      return RkgDispMpoPcJudgeSet(Out, RKG_DISP_MPO_PCJ_DST_MODE, (uint32_t)In->DstTop);
    }
    if ((int64_t)In->DstBottom > (int64_t)In->ModeHeight) {
      return RkgDispMpoPcJudgeSet(Out, RKG_DISP_MPO_PCJ_DST_MODE, (uint32_t)In->DstBottom);
    }
  }
  if (Tw < Sw) {
    return RkgDispMpoPcJudgeSet(Out, RKG_DISP_MPO_PCJ_SHRINK, Out->ScaleXMilli);
  }
  if (Th < Sh) {
    return RkgDispMpoPcJudgeSet(Out, RKG_DISP_MPO_PCJ_SHRINK, Out->ScaleYMilli);
  }
  if (Tw > Sw * (int64_t)RKG_DISP_MPO_PC_STRETCH_MAX) {
    return RkgDispMpoPcJudgeSet(Out, RKG_DISP_MPO_PCJ_STRETCH, Out->ScaleXMilli);
  }
  if (Th > Sh * (int64_t)RKG_DISP_MPO_PC_STRETCH_MAX) {
    return RkgDispMpoPcJudgeSet(Out, RKG_DISP_MPO_PCJ_STRETCH, Out->ScaleYMilli);
  }
  return RkgDispMpoPcJudgeSet(Out, RKG_DISP_MPO_PCJ_OK, 0u);
}

const char *
RkgDispCalcMpoPostCompJudgeName (uint32_t Result)
{
  switch (Result) {
    case RKG_DISP_MPO_PCJ_OK:
      return "post composition can be folded into the planes";
    case RKG_DISP_MPO_PCJ_PARAM:
      return "no post composition input";
    case RKG_DISP_MPO_PCJ_FLIP:
      return "post composition flips cannot be folded: the windows have no whole-frame mirror";
    case RKG_DISP_MPO_PCJ_ROTATION:
      return "post composition rotation cannot be folded: linear windows do not rotate";
    case RKG_DISP_MPO_PCJ_SRC_EMPTY:
      return "the post composition source rectangle is empty";
    case RKG_DISP_MPO_PCJ_DST_EMPTY:
      return "the post composition destination rectangle is empty";
    case RKG_DISP_MPO_PCJ_DST_MODE:
      return "the post composition destination rectangle exceeds the mode";
    case RKG_DISP_MPO_PCJ_SHRINK:
      return "post composition shrink (1/1000): the reported MaxShrinkFactor is 1.0";
    case RKG_DISP_MPO_PCJ_STRETCH:
      return "post composition stretch (1/1000) above the reported MaxStretchFactor 4.0";
    default:
      return "unknown";
  }
}

int32_t
RkgDispCalcMpoPostCompMap (const RKG_DISP_MPO_POSTCOMP_IN *In, int32_t V, uint32_t Vertical)
{
  int64_t S0;
  int64_t Sl;
  int64_t T0;
  int64_t Tl;
  int64_t Num;
  int64_t Q;

  if (In == NULL) {
    return V;
  }
  if (Vertical == 0u) {
    S0 = In->SrcLeft;
    Sl = (int64_t)In->SrcRight - In->SrcLeft;
    T0 = In->DstLeft;
    Tl = (int64_t)In->DstRight - In->DstLeft;
  } else {
    S0 = In->SrcTop;
    Sl = (int64_t)In->SrcBottom - In->SrcTop;
    T0 = In->DstTop;
    Tl = (int64_t)In->DstBottom - In->DstTop;
  }
  if (Sl <= 0) {
    return V;
  }
  // 向下取整：C 的整数除法向 0 截断，分子为负且除不尽时再减 1
  Num = ((int64_t)V - S0) * Tl;
  Q = Num / Sl;
  if (Num < 0 && (Num % Sl) != 0) {
    Q--;
  }
  Q += T0;
  if (Q > 0x7FFFFFFFll) {
    return 0x7FFFFFFF;
  }
  if (Q < -0x7FFFFFFFll - 1) {
    return (int32_t)(-0x7FFFFFFFll - 1);
  }
  return (int32_t)Q;
}

uint32_t
RkgDispCalcMpoPostCompFoldPlane (const RKG_DISP_MPO_POSTCOMP_IN *In, const RKG_DISP_MPO_PLANE_IN *P,
                                 RKG_DISP_MPO_PLANE_IN *Out)
{
  static const RKG_DISP_MPO_PLANE_IN Zero = { 0u };

  if (Out == NULL) {
    return 0u;
  }
  if (P == NULL) {
    *Out = Zero;
    return 0u;
  }
  *Out = *P;
  if (In == NULL) {
    return 0u;
  }
  if (P->DstLeft < In->SrcLeft || P->DstTop < In->SrcTop || P->DstRight > In->SrcRight ||
      P->DstBottom > In->SrcBottom) {
    return 0u;
  }
  Out->DstLeft = RkgDispCalcMpoPostCompMap(In, P->DstLeft, 0u);
  Out->DstRight = RkgDispCalcMpoPostCompMap(In, P->DstRight, 0u);
  Out->DstTop = RkgDispCalcMpoPostCompMap(In, P->DstTop, 1u);
  Out->DstBottom = RkgDispCalcMpoPostCompMap(In, P->DstBottom, 1u);
  return 1u;
}

// 开关 PostComp 的有效值与三处对外行为（判据见 dispout_mpo.h）。先按"不做"填好，全部条件满足时才填"做"。
uint32_t
RkgDispCalcMpoPostCompSwitch (uint32_t FromRegistry, uint32_t Value, uint32_t GpuDisplay, const uint32_t *ChildUids,
                              uint32_t ChildCount, RKG_DISP_MPO_POSTCOMP_SWITCH *Out)
{
  uint32_t i;

  if (Out == NULL) {
    return 0u;
  }
  Out->Raw = (FromRegistry != 0u) ? Value : RKG_DISP_DEF_POST_COMP;
  Out->Effective = 0u;
  Out->VirtualMode = 0u;
  Out->InstallDdi = 0u;
  Out->MaxStretchBits = RKG_DISP_MPO_SHRINK_1_BITS;
  Out->MaxShrinkBits = RKG_DISP_MPO_SHRINK_1_BITS;
  Out->Why = RKG_DISP_MPO_PC_SWITCH;
  Out->BadIndex = 0u;
  Out->BadUid = 0u;
  if (Out->Raw != 1u) {
    return 0u;
  }
  if (GpuDisplay == 0u) {
    Out->Why = RKG_DISP_MPO_PC_NO_DISPLAY;
    return 0u;
  }
  if (ChildUids == NULL || ChildCount == 0u) {
    Out->Why = RKG_DISP_MPO_PC_NO_CHILD;
    return 0u;
  }
  for (i = 0; i < ChildCount; i++) {
    if ((ChildUids[i] & RKG_DISP_MPO_PC_UID_HIGH_MASK) != 0u) {
      Out->Why = RKG_DISP_MPO_PC_CHILD_UID;
      Out->BadIndex = i;
      Out->BadUid = ChildUids[i];
      return 0u;
    }
  }
  Out->Effective = 1u;
  Out->VirtualMode = 1u;
  Out->InstallDdi = 1u;
  Out->MaxStretchBits = RKG_DISP_MPO_STRETCH_4_BITS;
  Out->Why = RKG_DISP_MPO_PC_ON;
  return 1u;
}

const char *
RkgDispCalcMpoPostCompWhyName (uint32_t Why)
{
  switch (Why) {
    case RKG_DISP_MPO_PC_ON:
      return "on";
    case RKG_DISP_MPO_PC_SWITCH:
      return "the switch is not 1";
    case RKG_DISP_MPO_PC_NO_DISPLAY:
      return "the display DDIs are not hooked";
    case RKG_DISP_MPO_PC_NO_CHILD:
      return "no video output child to check";
    case RKG_DISP_MPO_PC_CHILD_UID:
      return "a video output child has ChildUid bits 31..24 set";
    default:
      return "unknown";
  }
}

// =====================================================================================================================
// 每源的能力
// =====================================================================================================================
// 平面数直接取池算出来的数（含桌面）；RGB 平面数等于平面数，YUV 报 0（本驱动不报 YUV 叠加平面）；能力位与两个倍率是本源
// 的常量。平面数为 0（池不可用）时全 0：一个叠加平面都不报，倍率也不报，免得系统按 0 个平面又按有倍率解释。
// 平面数为 1 时只有层 0（开关 Mpo 为 0、探测档或池只剩桌面）：层 0 可以只扫分配中的一块并放大（几何与翻页共用
// RkgDispCalcMpoLayer0Geom），照报拉伸 RGB、双线性与高于双线性的滤波（不报垂直翻转），放大倍率按本口桌面窗口的类别报
// （Cluster 窗口 4.0、Esmart 窗口 8.0）；DeskWin 传 0（求不到口，不知道类别）时照旧报 1.0。
uint32_t
RkgDispCalcMpoCaps (uint32_t Planes, uint32_t DeskWin, uint32_t YuvPlanes, RKG_DISP_MPO_CAPS *Out)
{
  if (Out == NULL) {
    return 0u;
  }
  Out->MaxPlanes = 0u;
  Out->MaxRgbPlanes = 0u;
  Out->MaxYuvPlanes = 0u;
  Out->Caps = 0u;
  Out->MaxStretchBits = 0u;
  Out->MaxShrinkBits = 0u;
  if (Planes > RKG_DISP_MPO_MAX_PLANES) {
    return 0u;
  }
  if (Planes == 0u) {
    return 1u;
  }
  Out->MaxPlanes = Planes;
  Out->MaxRgbPlanes = Planes;
  Out->MaxYuvPlanes = 0u;
  if (Planes == 1u) {
    // 只有层 0：报拉伸 RGB、双线性与高于双线性的滤波，不报垂直翻转；倍率按本口桌面窗口的类别（Cluster 4、Esmart 8）。
    // 端口未知（DeskWin 0）时没有类别可按，照旧报 1.0——那一刻的答案可能过时（与能力行的 unknown 同一口径）。
    Out->Caps = RKG_DISP_MPO_CAP_STRETCH_RGB | RKG_DISP_MPO_CAP_BILINEAR | RKG_DISP_MPO_CAP_HIGH_FILTER;
    Out->MaxStretchBits = (DeskWin == 0u) ? RKG_DISP_MPO_SHRINK_1_BITS
                          : ((RkgDispCalcMpoWinIsCluster(DeskWin) != 0u) ? RKG_DISP_MPO_STRETCH_4_BITS
                                                                         : RKG_DISP_MPO_STRETCH_8_BITS);
    Out->MaxShrinkBits = RKG_DISP_MPO_SHRINK_1_BITS;
    return 1u;
  }
  Out->Caps = RKG_DISP_MPO_CAP_DEFAULT;
  // YUV 平面数取池里 Esmart 叠加窗口的个数（不超过平面数减 1，桌面那一层不是 YUV）；大于 0 时加拉伸 YUV，
  // 倍率不变：Esmart 的缩放器亮度与色度两组共用同一个上限。
  if (YuvPlanes != 0u) {
    Out->MaxYuvPlanes = (YuvPlanes > (Planes - 1u)) ? (Planes - 1u) : YuvPlanes;
    Out->Caps |= RKG_DISP_MPO_CAP_STRETCH_YUV;
  }
  Out->MaxStretchBits = RKG_DISP_MPO_STRETCH_8_BITS;
  Out->MaxShrinkBits = RKG_DISP_MPO_SHRINK_1_BITS;
  return 1u;
}

uint32_t
RkgDispCalcMpoYuvPlanes (const RKG_DISP_MPO_POOL *Pool)
{
  uint32_t Count = 0u;

  if (Pool == NULL) {
    return 0u;
  }
  // 两个叠加窗口一一判：Esmart 窗口能扫线性 YUV（Y2R 与色度平面在它里面），Cluster 窗口只有 AFBC 的 YUV。
  // 池给了哪一项看 Planes（2 = 第一个叠加窗口、3 = 两个都有）：窗口编号 0 是 CLUSTER0 的合法编号，不能按编号判。
  if (Pool->Planes >= 2u && RkgDispCalcMpoWinIsCluster(Pool->Overlay.Win) == 0u) {
    Count++;
  }
  if (Pool->Planes >= 3u && RkgDispCalcMpoWinIsCluster(Pool->Overlay2.Win) == 0u) {
    Count++;
  }
  return Count;
}

// =====================================================================================================================
// 第 3 版核对的逐平面判
// =====================================================================================================================
// 判据与顺序 [DSP-MPO-CHECK]。要点：
//   平面数与层号：平面数不超过池的平面数，层号小于平面数；
//   窗口：层 0 对池的桌面窗口，层 1 对池的叠加窗口——层号与池的窗口对不上就拒，免得把叠加平面写到桌面上；
//   格式：32 位 RGB 三种（A8R8G8B8、X8R8G8B8、A8B8G8R8），别的要经 blit 换格式，不再往下判；
//   矩形：源矩形左、上非负、宽高为正（分配边界不在这里判），目标矩形宽高为正
//     且右下不出源模式；目标矩形的左、上允许为负，裁剪归写表；
//   倍率：放大不超过 8 倍；缩小报 1.0，本驱动不放行降采样，因此先判降采样的奇宽（Esmart 的硬件要求），再判倍率；
//   旋转只许恒等，翻转只许垂直，混合只许不透明与预乘 Alpha，颜色空间必须等于本源的输出色彩空间（输出 0 收 0、
//   输出 12 收 12；硬件没有色调映射，不做混用），拉伸质量缩放时收 1 与 2（2 按最高档选滤波）、不缩放时 0/1/2 都放行，
//   SDRWhiteLevel 只许缺省的两个取值 0 与 1000；
//   不恒等的合成后参数：先判这一项能否折算，再要求平面在 S 之内，然后各平面按折算后的目标矩形走上面各条，
//   层 0 改按"桌面窗口裁剪加缩放"判；翻页不写折算后的窗口时（PostFlip 为 0），各条都通过也整次拒绝。
// 每一条都只写第一个失败：后面的平面按前面的拒绝处理，一次拒绝就是一次不写窗口。
static const RKG_DISP_MPO_CHECK3 RkgDispMpoZeroCheck = { 0u };

// AFBC 裁剪共用的一条源矩形规则（核对与写表共用一份）。
// 只要求落在分配之内：左、上非负，右、下不越出分配宽高；右下不要求落在超块边界，分配自己的尾块可以不足 16 像素。
// 左上不落在超块边界时由 TRANSFORM_OFFSET 表达块内偏移，HEAD_PTR 仍是分配基址，头表行距仍按分配宽算。
// 沿用参考实现的做法，另按 TRM 的 Cluster 约束第 9、10 条补两条：隔 3 行取（GT4）时源的顶边是 4 的倍数、隔 1 行取
// （GT2）时是 2 的倍数 [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:1357-1358]。
// 输出另给两个块内偏移与超块列数，写表按它们填 TRANSFORM_OFFSET 与 AFBCD_VIR_WIDTH 的 [31:16]。
// 返回 0 时 Field/Value/Why 给核对日志；写表把同一种失败换成 REJ_LAYOUT，两处不会各算一套。
typedef struct _RKG_DISP_MPO_AFBC_SRC {
  uint32_t    Left;
  uint32_t    Top;
  uint32_t    Width;
  uint32_t    Height;
  uint32_t    OffsetX;     // 块内横向偏移 = 左 ÷ 16 的余数（TRANSFORM_OFFSET 的低 16 位）
  uint32_t    OffsetY;     // 块内竖向偏移 = 上 ÷ 8 的余数（半块模式一条超块 8 行，TRANSFORM_OFFSET 的高 16 位）
  uint32_t    TileNum;     // 超块列数 = ⌈(宽 + 块内横向偏移) ÷ 16⌉
  uint32_t    Field;
  uint32_t    Value;
  const char *Why;
} RKG_DISP_MPO_AFBC_SRC;

static uint32_t
RkgDispMpoAfbcSource (int32_t Left, int32_t Top, uint32_t Width, uint32_t Height, uint32_t AllocW,
                      uint32_t AllocH, uint32_t Skip, RKG_DISP_MPO_AFBC_SRC *Out)
{
  RKG_DISP_MPO_AFBC_SRC Zero = { 0u };
  uint64_t                Right;
  uint64_t                Bottom;

  *Out = Zero;
  if (AllocW == 0u) {
    Out->Field = RKG_DISP_MPO_F_ALLOC_WIDTH;
    Out->Why = "the afbc allocation width is zero";
    return 0u;
  }
  if (AllocH == 0u) {
    Out->Field = RKG_DISP_MPO_F_ALLOC_HEIGHT;
    Out->Why = "the afbc allocation height is zero";
    return 0u;
  }
  if (Left < 0) {
    Out->Field = RKG_DISP_MPO_F_SRC_LEFT;
    Out->Value = (uint32_t)Left;
    Out->Why = "the afbc source rectangle exceeds the allocation";
    return 0u;
  }
  if (Top < 0) {
    Out->Field = RKG_DISP_MPO_F_SRC_TOP;
    Out->Value = (uint32_t)Top;
    Out->Why = "the afbc source rectangle exceeds the allocation";
    return 0u;
  }
  Right = (uint64_t)(uint32_t)Left + Width;
  Bottom = (uint64_t)(uint32_t)Top + Height;
  if (Right > AllocW) {
    Out->Field = RKG_DISP_MPO_F_SRC_RIGHT;
    Out->Value = (uint32_t)Right;
    Out->Why = "the afbc source rectangle exceeds the allocation";
    return 0u;
  }
  if (Bottom > AllocH) {
    Out->Field = RKG_DISP_MPO_F_SRC_BOTTOM;
    Out->Value = (uint32_t)Bottom;
    Out->Why = "the afbc source rectangle exceeds the allocation";
    return 0u;
  }
  // 隔行取时顶边还要按取行步长对齐：隔 3 行取取 4 的倍数、隔 1 行取取 2 的倍数
  // [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:1357-1358]。
  if (Skip == RKG_DISP_SCALE_SKIP_4 && (((uint32_t)Top & 3u) != 0u)) {
    Out->Field = RKG_DISP_MPO_F_AFBC_TOP_GT4;
    Out->Value = (uint32_t)Top;
    Out->Why = "with every fourth line skipped the afbc source top must be a multiple of 4";
    return 0u;
  }
  if (Skip == RKG_DISP_SCALE_SKIP_2 && (((uint32_t)Top & 1u) != 0u)) {
    Out->Field = RKG_DISP_MPO_F_AFBC_TOP_GT2;
    Out->Value = (uint32_t)Top;
    Out->Why = "with every second line skipped the afbc source top must be a multiple of 2";
    return 0u;
  }
  Out->Left = (uint32_t)Left;
  Out->Top = (uint32_t)Top;
  Out->Width = Width;
  Out->Height = Height;
  Out->OffsetX = (uint32_t)Left & (RKG_DISP_MPO_CL_AFBC_BLOCK - 1u);
  Out->OffsetY = (uint32_t)Top & 7u;
  // 超块列数按源宽加块内横向偏移：厂商内核 afbc_tile_num = ALIGN(actual_w + afbc_xoffset % block_w, block_w) / block_w
  // [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:8569、:8609]。
  Out->TileNum = (Width + Out->OffsetX + RKG_DISP_MPO_CL_AFBC_BLOCK - 1u) / RKG_DISP_MPO_CL_AFBC_BLOCK;
  return 1u;
}

// 一次拒绝：填平面序号、字段与取值。PlaneIn 非空时带上它的层号、窗口与完整输入，供日志写出对象。
static uint32_t
RkgDispMpoReject (RKG_DISP_MPO_CHECK3 *Out, uint32_t Plane, uint32_t Field, uint32_t Value,
                  const RKG_DISP_MPO_PLANE_IN *PlaneIn)
{
  Out->Result = RKG_DISP_MPO_CHK_REJECT;
  Out->Plane = Plane;
  Out->Field = Field;
  Out->Value = Value;
  if (PlaneIn != NULL) {
    Out->LayerIndex = PlaneIn->LayerIndex;
    Out->Win = PlaneIn->Window;
    Out->Attr = *PlaneIn;
    Out->HasAttr = 1u;
  }
  return Out->Result;
}

// 带原因串的拒绝：字段码与取值之外，另给调用方一句英文原因（日志接在行尾）。
static uint32_t
RkgDispMpoRejectWhy (RKG_DISP_MPO_CHECK3 *Out, uint32_t Plane, uint32_t Field, uint32_t Value,
                     const RKG_DISP_MPO_PLANE_IN *PlaneIn, const char *Why)
{
  (void)RkgDispMpoReject(Out, Plane, Field, Value, PlaneIn);
  Out->Why = Why;
  return Out->Result;
}

// 倍率按 1/1000 报，日志里 8010 就是 8.01 倍。位型常量表达不了小数，整数相除能表达。
static uint32_t
RkgDispMpoScaleMilli (uint32_t Dst, uint32_t Src)
{
  uint64_t Milli = ((uint64_t)Dst * 1000u) / Src;

  return (Milli > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)Milli;
}

// 平面按层号归位（核对与第 3 版翻页共用，规则见 dispout_mpo.h）。判序：平面数 → 逐平面的层号上限 → 同层两次。
// 关着的平面也占它的层：同一层既开又关，系统的意思说不清，按同层两次拒。
static const RKG_DISP_MPO_LAYER_SET RkgDispMpoZeroLayerSet = { 0u };

uint32_t
RkgDispCalcMpoLayerSet (const RKG_DISP_MPO_LS_PLANE *Planes, uint32_t Count, uint32_t Limit,
                        RKG_DISP_MPO_LAYER_SET *Out)
{
  uint32_t Layer;
  uint32_t Bit;
  uint32_t i;

  if (Out == NULL) {
    return RKG_DISP_MPO_CHK_REJECT;
  }
  *Out = RkgDispMpoZeroLayerSet;
  for (i = 0u; i < RKG_DISP_MPO_MAX_PLANES; i++) {
    Out->Index[i] = RKG_DISP_MPO_LS_NONE;
  }
  if (Count == 0u) {
    Out->Result = RKG_DISP_MPO_CHK_OFF;
    return Out->Result;
  }
  Out->Result = RKG_DISP_MPO_CHK_REJECT;
  if (Planes == NULL) {
    Out->Field = RKG_DISP_MPO_F_PARAM;
    Out->Value = Count;
    return Out->Result;
  }
  if (Count > RKG_DISP_MPO_MAX_PLANES) {
    Out->Field = RKG_DISP_MPO_F_COUNT;
    Out->Value = Count;
    return Out->Result;
  }
  if (Limit == 0u) {
    Limit = 1u;
  }
  for (i = 0u; i < Count; i++) {
    Layer = Planes[i].LayerIndex;
    if (Planes[i].Enabled != 0u && Layer >= Limit) {
      Out->Plane = i;
      Out->Field = RKG_DISP_MPO_F_LAYER;
      Out->Value = Layer;
      return Out->Result;
    }
    if (Layer >= RKG_DISP_MPO_MAX_PLANES) {
      continue;                                    // 关着、层号又越界：没有窗口可关，不算提到
    }
    Bit = 1u << Layer;
    if ((Out->Listed & Bit) != 0u) {
      Out->Plane = i;
      Out->Field = RKG_DISP_MPO_F_LAYER_TWICE;
      Out->Value = Layer;
      return Out->Result;
    }
    Out->Listed |= Bit;
    Out->Index[Layer] = i;
    if (Planes[i].Enabled != 0u) {
      Out->On |= Bit;
    }
  }
  Out->Plane = 0u;
  Out->Result = (Out->On != 0u) ? RKG_DISP_MPO_CHK_OK : RKG_DISP_MPO_CHK_OFF;
  return Out->Result;
}

// =====================================================================================================================
// 叠加窗口的分派（核对与第 3 版翻页共用，规则见 dispout_mpo.h）
// =====================================================================================================================
static const RKG_DISP_MPO_ASSIGN RkgDispMpoZeroAssign = { 0u };

// 往定长缓冲里接一段常量字符串（共用代码里没有 RtlStringCbPrintfA）。Used 是已用的字节数，Buf 是缓冲的大小；
// 截断时仍以 0 结尾。回接完的字节数。
static uint32_t
RkgDispMpoAppend (char *Dst, uint32_t Used, uint32_t Buf, const char *Src)
{
  if (Dst == NULL || Buf == 0u) {
    return 0u;
  }
  while (Src != NULL && *Src != '\0' && (Used + 1u) < Buf) {
    Dst[Used] = *Src;
    Used++;
    Src++;
  }
  Dst[(Used < Buf) ? Used : (Buf - 1u)] = '\0';
  return Used;
}

// 一个窗口能不能放这一层的平面。不看编号是不是 0：编号 0 就是 CLUSTER0，池里有没有这一项由调用方按 Pool.Planes 判
// （见 RkgDispCalcMpoAssign 的 ItemOn）。按编号判会把 CLUSTER0 当成"没有窗口"。
static uint32_t
RkgDispMpoWinFits (uint32_t Win, uint32_t Need)
{
  if (Need == RKG_DISP_MPO_NEED_ESMART) {
    return (RkgDispCalcMpoWinIsCluster(Win) == 0u) ? 1u : 0u;
  }
  if (Need == RKG_DISP_MPO_NEED_CLUSTER) {
    return (RkgDispCalcMpoWinIsCluster(Win) != 0u) ? 1u : 0u;
  }
  return 1u;
}

// 要的窗口类别没有可用的窗口时的原因串。
static const char *
RkgDispMpoNeedWhy (uint32_t Need)
{
  if (Need == RKG_DISP_MPO_NEED_ESMART) {
    return "a yuv plane needs an esmart window";
  }
  if (Need == RKG_DISP_MPO_NEED_CLUSTER) {
    return "an afbc plane needs a cluster window";
  }
  return "the pool has no overlay window";
}

// 拒绝：清掉分派结果（这一笔不写窗口、不关窗口），写层号、字段与取值，原因接进 Why。
static uint32_t
RkgDispMpoAsReject (RKG_DISP_MPO_ASSIGN *Out, uint32_t Reason, uint32_t Layer, uint32_t Value, const char *Why)
{
  uint32_t L;

  Out->Result = Reason;
  Out->Layer = Layer;
  Out->Field = RKG_DISP_MPO_F_WINDOW;
  Out->Value = Value;
  for (L = 0u; L < RKG_DISP_MPO_AS_LAYERS; L++) {
    Out->Win[L] = 0u;
    Out->Item[L] = RkgDispMpoZeroAssign.Item[L];
    Out->Close[L] = 0u;
  }
  Out->CloseOn = 0u;
  Out->WinOn = 0u;
  (void)RkgDispMpoAppend(Out->Why, 0u, (uint32_t)sizeof(Out->Why), Why);
  return Out->Result;
}

// "layer <L> is not in this call and sits on <窗口>; the layer order needs it on <窗口>"：层号只有 1、2，窗口名取
// 窗口标签表，不必写整数转字符串。
static uint32_t
RkgDispMpoAsRejectOrder (RKG_DISP_MPO_ASSIGN *Out, uint32_t Layer, uint32_t SitsOn, uint32_t Needed)
{
  char     Text[3];
  uint32_t Used;

  (void)RkgDispMpoAsReject(Out, RKG_DISP_MPO_AS_ORDER, Layer, Needed, "");
  Text[0] = (char)('0' + (char)Layer);
  Text[1] = '\0';
  Text[2] = '\0';
  Used = RkgDispMpoAppend(Out->Why, 0u, (uint32_t)sizeof(Out->Why), "layer ");
  Used = RkgDispMpoAppend(Out->Why, Used, (uint32_t)sizeof(Out->Why), Text);
  Used = RkgDispMpoAppend(Out->Why, Used, (uint32_t)sizeof(Out->Why), " is not in this call and sits on ");
  Used = RkgDispMpoAppend(Out->Why, Used, (uint32_t)sizeof(Out->Why), RkgDispCalcMpoWinLabel(SitsOn));
  Used = RkgDispMpoAppend(Out->Why, Used, (uint32_t)sizeof(Out->Why), "; the layer order needs it on ");
  (void)RkgDispMpoAppend(Out->Why, Used, (uint32_t)sizeof(Out->Why), RkgDispCalcMpoWinLabel(Needed));
  return Out->Result;
}

// "layer <L> is open and no window is recorded for it"：没列出而开着的层没有窗口记录（WasOn 为 0）时按层序拒，
// 不能拿编号 0 顶替（0 是 CLUSTER0，会把层序判成对的）。
static uint32_t
RkgDispMpoAsRejectNoWin (RKG_DISP_MPO_ASSIGN *Out, uint32_t Layer, uint32_t Needed)
{
  char     Text[3];
  uint32_t Used;

  (void)RkgDispMpoAsReject(Out, RKG_DISP_MPO_AS_ORDER, Layer, Needed, "");
  Text[0] = (char)('0' + (char)Layer);
  Text[1] = '\0';
  Text[2] = '\0';
  Used = RkgDispMpoAppend(Out->Why, 0u, (uint32_t)sizeof(Out->Why), "layer ");
  Used = RkgDispMpoAppend(Out->Why, Used, (uint32_t)sizeof(Out->Why), Text);
  Used = RkgDispMpoAppend(Out->Why, Used, (uint32_t)sizeof(Out->Why),
                          " is open and no window is recorded for it; the layer order needs it on ");
  (void)RkgDispMpoAppend(Out->Why, Used, (uint32_t)sizeof(Out->Why), RkgDispCalcMpoWinLabel(Needed));
  return Out->Result;
}

uint32_t
RkgDispCalcMpoPlaneNeed (uint32_t Format, uint32_t Layout)
{
  RKG_DISP_MPO_YUV_FMT Yuv;

  if (Layout == RKG_DISP_MPO_LAYOUT_AFBC) {
    return RKG_DISP_MPO_NEED_CLUSTER;
  }
  if (RkgDispCalcMpoYuvFormat(Format, &Yuv) != 0u) {
    return RKG_DISP_MPO_NEED_ESMART;
  }
  return RKG_DISP_MPO_NEED_ANY;
}

uint32_t
RkgDispCalcMpoAssign (const RKG_DISP_MPO_ASSIGN_IN *In, RKG_DISP_MPO_ASSIGN *Out)
{
  const RKG_DISP_MPO_WIN *Up;
  const RKG_DISP_MPO_WIN *Down;
  const RKG_DISP_MPO_WIN *Pick;
  const RKG_DISP_MPO_WIN *Items[RKG_DISP_MPO_AS_LAYERS];   // 层号对应的缺省窗口：层 1 上、层 2 下
  uint32_t                ItemOn[RKG_DISP_MPO_AS_LAYERS];  // 池给了这一项没有（按 Pool.Planes 判，不看窗口编号）
  uint32_t                WinOn;                           // 位 0/1 = 这一层分到了窗口（Win[L] 有效）
  uint32_t                Need;
  uint32_t                Win;
  uint32_t                Was;
  uint32_t                On;
  uint32_t                Used;
  uint32_t                CloseCount;
  uint32_t                L;
  uint32_t                K;

  if (Out == NULL) {
    return RKG_DISP_MPO_AS_PARAM;
  }
  *Out = RkgDispMpoZeroAssign;
  if (In == NULL || In->Pool == NULL) {
    Out->Result = RKG_DISP_MPO_AS_PARAM;
    return Out->Result;
  }
  Up = &In->Pool->Overlay;
  Down = &In->Pool->Overlay2;
  Items[0] = Up;
  Items[1] = Down;
  // 池给了这一项没有：按池的平面数判（2 = 只有第一个叠加窗口、3 = 两个都有）。窗口编号 0 是 CLUSTER0 的合法编号，
  // 不能按编号判。
  ItemOn[0] = (In->Pool->Planes >= 2u) ? 1u : 0u;
  ItemOn[1] = (In->Pool->Planes >= 3u) ? 1u : 0u;
  WinOn = 0u;
  Out->Result = RKG_DISP_MPO_AS_OK;
  // 这次调用之后开着的叠加层数：这次开着 + 没列出而调用之前开着
  On = 0u;
  for (L = 0u; L < RKG_DISP_MPO_AS_LAYERS; L++) {
    if (In->Layer[L].State == RKG_DISP_MPO_AS_ON || In->Layer[L].State == RKG_DISP_MPO_AS_OPEN) {
      On++;
    }
  }
  // n = 2：层 1 取上窗口、层 2 取下窗口（与按层号固定取相同）。没列出而开着的那层必须已经在层号要求的窗口上。
  if (On == 2u) {
    for (L = 0u; L < RKG_DISP_MPO_AS_LAYERS; L++) {
      Need = In->Layer[L].Need;
      Win = Items[L]->Win;
      if (In->Layer[L].State == RKG_DISP_MPO_AS_ON) {
        if (ItemOn[L] == 0u || RkgDispMpoWinFits(Win, Need) == 0u) {
          return RkgDispMpoAsReject(Out, RKG_DISP_MPO_AS_WINDOW, L + 1u, Win, RkgDispMpoNeedWhy(Need));
        }
        Out->Win[L] = Win;
        Out->Item[L] = *Items[L];
        WinOn |= 1u << L;
      } else if (In->Layer[L].State == RKG_DISP_MPO_AS_OPEN) {
        Was = In->Layer[L].WasWin;
        if (In->Layer[L].WasOn == 0u) {
          return RkgDispMpoAsRejectNoWin(Out, L + 1u, Win);
        }
        if (ItemOn[L] == 0u || RkgDispMpoWinFits(Win, Need) == 0u || Was != Win) {
          return RkgDispMpoAsRejectOrder(Out, L + 1u, Was, Win);
        }
        Out->Win[L] = Was;
        Out->Item[L] = *Items[L];
        WinOn |= 1u << L;
      }
    }
  } else if (On == 1u) {
    // n = 1：没列出而开着的那层留在原窗口；列出的那层按缺省窗口 → 另一个叠加窗口的顺序取第一个合需要的。
    // 留在原窗口的那层也填上原窗口与它的池项：翻页按 Win/Item 写每一层，不另记它上次的窗口。
    for (L = 0u; L < RKG_DISP_MPO_AS_LAYERS; L++) {
      if (In->Layer[L].State == RKG_DISP_MPO_AS_OPEN) {
        Was = In->Layer[L].WasWin;
        // 没有窗口记录（WasOn 为 0）时不给窗口：编号 0 不能拿来顶替（那会把它当成 CLUSTER0）
        if (In->Layer[L].WasOn != 0u) {
          Out->Win[L] = Was;
          WinOn |= 1u << L;
          if (ItemOn[0] != 0u && Was == Up->Win) {
            Out->Item[L] = *Up;
          } else if (ItemOn[1] != 0u && Was == Down->Win) {
            Out->Item[L] = *Down;
          }
        }
        continue;
      }
      if (In->Layer[L].State != RKG_DISP_MPO_AS_ON) {
        continue;
      }
      Need = In->Layer[L].Need;
      Pick = NULL;
      if (ItemOn[L] != 0u && RkgDispMpoWinFits(Items[L]->Win, Need) != 0u) {
        Pick = Items[L];
      } else if (ItemOn[1u - L] != 0u && RkgDispMpoWinFits(Items[1u - L]->Win, Need) != 0u) {
        Pick = Items[1u - L];
      }
      if (Pick == NULL) {
        return RkgDispMpoAsReject(Out, RKG_DISP_MPO_AS_WINDOW, L + 1u, Items[L]->Win, RkgDispMpoNeedWhy(Need));
      }
      Out->Win[L] = Pick->Win;
      Out->Item[L] = *Pick;
      WinOn |= 1u << L;
    }
  }
  // 调用之前开着（WasOn 非 0）而这一笔没有层落在它上面的池叠加窗口：关掉它。这次写到的窗口、没列出而开着且留在原窗口
  // 的层占着的窗口都不关，同一个窗口不会既写又关。窗口编号可以是 CLUSTER0，所以"有没有"一律按 WasOn 与 WinOn 判。
  CloseCount = 0u;
  for (L = 0u; L < RKG_DISP_MPO_AS_LAYERS; L++) {
    Was = In->Layer[L].WasWin;
    if (In->Layer[L].WasOn == 0u ||
        ((ItemOn[0] == 0u || Was != Up->Win) && (ItemOn[1] == 0u || Was != Down->Win))) {
      continue;
    }
    Used = 0u;
    for (K = 0u; K < RKG_DISP_MPO_AS_LAYERS; K++) {
      if ((WinOn & (1u << K)) != 0u && Out->Win[K] == Was) {
        Used = 1u;
      }
      if (In->Layer[K].State == RKG_DISP_MPO_AS_OPEN && In->Layer[K].WasOn != 0u &&
          In->Layer[K].WasWin == Was) {
        Used = 1u;
      }
      if ((Out->CloseOn & (1u << K)) != 0u && Out->Close[K] == Was) {
        Used = 1u;
      }
    }
    if (Used != 0u || CloseCount >= RKG_DISP_MPO_AS_LAYERS) {
      continue;
    }
    Out->Close[CloseCount] = Was;
    Out->CloseOn |= 1u << CloseCount;
    CloseCount++;
  }
  Out->WinOn = WinOn;
  return Out->Result;
}

uint32_t
RkgDispCalcMpoAssignPlanes (const RKG_DISP_MPO_POOL *Pool, const RKG_DISP_MPO_PLANE_IN *Planes, uint32_t Count,
                            RKG_DISP_MPO_ASSIGN *Out)
{
  RKG_DISP_MPO_ASSIGN_IN In;
  const RKG_DISP_MPO_PLANE_IN *P;
  uint32_t               L;
  uint32_t               i;

  if (Out == NULL) {
    return RKG_DISP_MPO_AS_PARAM;
  }
  if (Pool == NULL || Planes == NULL) {
    *Out = RkgDispMpoZeroAssign;
    Out->Result = RKG_DISP_MPO_AS_PARAM;
    return Out->Result;
  }
  // 平面表只用来定各层的需要：层 1、层 2 列出而开着的那一个
  In.Pool = Pool;
  for (L = 0u; L < RKG_DISP_MPO_AS_LAYERS; L++) {
    In.Layer[L].State = RKG_DISP_MPO_AS_NONE;
    In.Layer[L].Need = RKG_DISP_MPO_NEED_ANY;
    In.Layer[L].WasWin = 0u;
    In.Layer[L].WasOn = 0u;
  }
  for (i = 0u; i < Count; i++) {
    P = &Planes[i];
    if (P->Enabled == 0u || P->LayerIndex == 0u || P->LayerIndex > RKG_DISP_MPO_AS_LAYERS) {
      continue;
    }
    L = P->LayerIndex - 1u;
    In.Layer[L].State = RKG_DISP_MPO_AS_ON;
    In.Layer[L].Need = RkgDispCalcMpoPlaneNeed(P->Format, P->Layout);
  }
  return RkgDispCalcMpoAssign(&In, Out);
}

// 一个平面在日志里写的窗口：层 0 取桌面窗口，层 1、层 2 取分派结果里那一层的窗口。核对的放行行与拒绝的取证行
// 都按它写，两处不会各算一套；分派失败时叠加层返回 0（日志写 none），真正判过的窗口由拒绝行给出。
uint32_t
RkgDispCalcMpoLayerWindow (uint32_t LayerIndex, uint32_t DeskWin, const RKG_DISP_MPO_ASSIGN *Asg)
{
  if (LayerIndex == 0u) {
    return DeskWin;
  }
  if (Asg == NULL || LayerIndex > RKG_DISP_MPO_AS_LAYERS) {
    return 0u;
  }
  return Asg->Win[LayerIndex - 1u];
}

// ---- 核对与翻页共用的平面写表入参 ------------------------------------------------------------------------------
// 叠加平面的写表在 RkgDispMpoPlaneTable（下面"多平面翻页"一节）里，核对先声明再用。
static uint32_t RkgDispMpoPlaneTable(const RKG_DISP_MPO_WIN_IN *Over, uint32_t SysStatus0, RKG_DISP_MPO_OV_PLAN *Plan,
                                     uint32_t *Kind, uint32_t *Field, int32_t *Value);
// Cluster 写表的拒绝码换到 Esmart 写表那一套（定义在写表一节），层 0 的试算也用它分辨字段。
static uint32_t RkgDispMpoClToWinResult(uint32_t R);

void
RkgDispCalcMpoPlaneWinIn (const RKG_DISP_MPO_PLANE_IN *P, const RKG_DISP_MPO_WIN *PoolWin, uint32_t ScreenW,
                          uint32_t ScreenH, uint64_t Pa, uint32_t Encoding, uint32_t Csc, RKG_DISP_MPO_WIN_IN *Out)
{
  static const RKG_DISP_MPO_WIN_IN Zero = { 0u };

  if (Out == NULL) {
    return;
  }
  *Out = Zero;
  if (P == NULL || PoolWin == NULL) {
    return;
  }
  // 窗口取分到的池项：核对与翻页都按 RkgDispCalcMpoAssign 的结果取项，窗口与读通道号同一个来源
  Out->Window = PoolWin->Win;
  Out->Format = P->Format;
  Out->FlipVertical = ((P->FlipFlags & RKG_DISP_MPO_FLIP_VERTICAL) != 0u) ? 1u : 0u;
  Out->YrgbId = PoolWin->YrgbId;
  Out->UvId = PoolWin->UvId;
  Out->Bus = PoolWin->Bus;
  Out->Encoding = Encoding;
  Out->Csc = Csc;
  Out->Pitch = P->Pitch;
  Out->StretchQuality = P->StretchQuality;
  Out->ScreenW = ScreenW;
  Out->ScreenH = ScreenH;
  Out->SrcLeft = P->SrcLeft;
  Out->SrcTop = P->SrcTop;
  Out->SrcRight = P->SrcRight;
  Out->SrcBottom = P->SrcBottom;
  Out->DstLeft = P->DstLeft;
  Out->DstTop = P->DstTop;
  Out->DstRight = P->DstRight;
  Out->DstBottom = P->DstBottom;
  Out->Pa = Pa;
  Out->Layout = P->Layout;
  Out->BufW = P->AllocWidth;
  Out->BufH = P->AllocHeight;
}

// 写表的拒绝字段（RKG_DISP_MPO_WF_*）换成核对的字段码（RKG_DISP_MPO_F_*）。核对日志另把写表的字段名写进原因串，
// 这里只取最接近的那一个核对字段，让系统收到的失败平面与字段有意义。
static uint32_t
RkgDispMpoWfToField (uint32_t Wf)
{
  switch (Wf) {
    case RKG_DISP_MPO_WF_WINDOW:
    case RKG_DISP_MPO_WF_IDS:
    case RKG_DISP_MPO_WF_IDS_UV:
    case RKG_DISP_MPO_WF_IDS_SAME:
    case RKG_DISP_MPO_WF_POWER:
      return RKG_DISP_MPO_F_WINDOW;
    case RKG_DISP_MPO_WF_FORMAT:
      return RKG_DISP_MPO_F_FORMAT;
    case RKG_DISP_MPO_WF_SRC_LEFT:
      return RKG_DISP_MPO_F_SRC_LEFT;
    case RKG_DISP_MPO_WF_SRC_TOP:
      return RKG_DISP_MPO_F_SRC_TOP;
    case RKG_DISP_MPO_WF_SRC_W:
    case RKG_DISP_MPO_WF_SRC_MAX:
      return RKG_DISP_MPO_F_SRC_RIGHT;
    case RKG_DISP_MPO_WF_SRC_H:
      return RKG_DISP_MPO_F_SRC_BOTTOM;
    case RKG_DISP_MPO_WF_SCREEN:
    case RKG_DISP_MPO_WF_DST:
    case RKG_DISP_MPO_WF_CLIP:
      return RKG_DISP_MPO_F_DST_RIGHT;
    case RKG_DISP_MPO_WF_SCALE:
      return RKG_DISP_MPO_F_SCALE;
    case RKG_DISP_MPO_WF_ODD:
      return RKG_DISP_MPO_F_SRC_WIDTH;
    case RKG_DISP_MPO_WF_PITCH:
    case RKG_DISP_MPO_WF_ALLOC:
      return RKG_DISP_MPO_F_ALLOC_WIDTH;
    case RKG_DISP_MPO_WF_CHROMA_OFFSET:
      return RKG_DISP_MPO_F_CHROMA_OFFSET;
    case RKG_DISP_MPO_WF_COLOR_SPACE:
      return RKG_DISP_MPO_F_COLOR_SPACE;
    case RKG_DISP_MPO_WF_FLIP:
      return RKG_DISP_MPO_F_FLIP;
    case RKG_DISP_MPO_WF_LAYOUT:
      return RKG_DISP_MPO_F_LAYOUT;
    case RKG_DISP_MPO_WF_BLEND:
      return RKG_DISP_MPO_F_BLEND;
    default:
      return RKG_DISP_MPO_F_PARAM;
  }
}

// 倍率越界时报的倍率（1/1000）：按写表的裁剪算式（目标裁到屏内、源按比例向下取整、至少 1 像素）算两个轴裁剪后的
// 倍率，先报超出本类窗口上限（Esmart 1/8～8、Cluster 1/4～4）的 X 轴，否则报 Y 轴。
static uint32_t
RkgDispMpoClipScaleMilli (const RKG_DISP_MPO_PLANE_IN *P, uint32_t ModeW, uint32_t ModeH, uint32_t Cl)
{
  uint64_t Limit = (Cl != 0u) ? RKG_DISP_MPO_CL_SCALE_MAX : 8u;
  int64_t  Clip[2];
  int64_t  Span[2];
  int64_t  SrcSpan[2];
  int64_t  Lo;
  int64_t  Hi;
  int64_t  Src;
  uint32_t Milli[2];
  uint32_t a;

  Lo = (P->DstLeft > 0) ? P->DstLeft : 0;
  Hi = ((int64_t)P->DstRight < (int64_t)ModeW) ? P->DstRight : (int64_t)ModeW;
  Clip[0] = Hi - Lo;
  Lo = (P->DstTop > 0) ? P->DstTop : 0;
  Hi = ((int64_t)P->DstBottom < (int64_t)ModeH) ? P->DstBottom : (int64_t)ModeH;
  Clip[1] = Hi - Lo;
  Span[0] = (int64_t)P->DstRight - P->DstLeft;
  Span[1] = (int64_t)P->DstBottom - P->DstTop;
  SrcSpan[0] = (int64_t)P->SrcRight - P->SrcLeft;
  SrcSpan[1] = (int64_t)P->SrcBottom - P->SrcTop;
  for (a = 0u; a < 2u; a++) {
    if (Clip[a] <= 0 || Span[a] <= 0 || SrcSpan[a] <= 0) {
      Milli[a] = 0u;
      continue;
    }
    Src = (Clip[a] * SrcSpan[a]) / Span[a];
    Src = (Src < 1) ? 1 : Src;
    Milli[a] = RkgDispMpoScaleMilli((uint32_t)Clip[a], (uint32_t)Src);
  }
  if ((uint64_t)Milli[0] > Limit * 1000u || (uint64_t)Milli[0] * Limit < 1000u) {
    return Milli[0];
  }
  return Milli[1];
}

// ---- 层 0（桌面窗口）的几何：核对与翻页共用 --------------------------------------------------------------------------------------
// 虚拟模式下系统让平面 0 自己放大：源矩形可以是分配中的一块、目标矩形可以不铺满源模式。屏上几何按两步复合
// （RkgDispCalcMpoLayer0Geom），写表入参按复合后的几何填（RkgDispCalcMpoLayer0WinIn），写表按
// RkgDispMpoLayer0Table 排——核对试算与翻页排表调的是同一个函数、同一张表，两处对同一个平面的结论相同。
// 写表结果按窗口类别与布局三选一，与叠加平面的写表共用同一套代号（RKG_DISP_MPO_OV_PLAN 的 E/C/A，定义在头里）。

void
RkgDispCalcMpoLayer0Geom (const RKG_DISP_MPO_PLANE_IN *P, const RKG_DISP_WIN_GEOM *Rec,
                          uint32_t ModeW, uint32_t ModeH, RKG_DISP_MPO_LAYER0_GEOM *Out)
{
  static const RKG_DISP_MPO_LAYER0_GEOM Zero = { 0u };
  int64_t  DstW;
  int64_t  DstH;
  uint32_t UseRec;

  if (Out == NULL) {
    return;
  }
  *Out = Zero;
  if (P == NULL || P->SrcRight <= P->SrcLeft || P->SrcBottom <= P->SrcTop ||
      P->DstRight <= P->DstLeft || P->DstBottom <= P->DstTop) {
    return;                                       // 空矩形：清 0（核对按字段拒）
  }
  Out->SrcLeft = P->SrcLeft;
  Out->SrcTop = P->SrcTop;
  Out->SrcW = (uint32_t)(P->SrcRight - P->SrcLeft);
  Out->SrcH = (uint32_t)(P->SrcBottom - P->SrcTop);
  // 拉伸质量原样带进复合几何：核对试算按它选横向滤波，翻页一侧的 Esmart 桌面也按它选（两处同一个来源）。
  Out->StretchQuality = P->StretchQuality;
  // 窗口几何记录把源模式整幅映射到缩放计划的矩形。记录可用时按它复合；没有记录、正赶上改写或记录的源宽高
  // 与本源模式不等（记录还属于上一次提交）时按 1:1 复合——屏上目标矩形就是平面的目标矩形。
  UseRec = (Rec != NULL && Rec->Plan.Result == RKG_DISP_SCALE_OK && Rec->SrcW != 0u && Rec->SrcH != 0u &&
            Rec->DstW != 0u && Rec->DstH != 0u && Rec->SrcW == ModeW && Rec->SrcH == ModeH) ? 1u : 0u;
  DstW = (int64_t)P->DstRight - P->DstLeft;
  DstH = (int64_t)P->DstBottom - P->DstTop;
  if (UseRec != 0u) {
    Out->ScreenW = Rec->DstW;
    Out->ScreenH = Rec->DstH;
    // 目标矩形按记录的映射换到本口有效区：x' = 计划左 + x × 计划宽 ÷ 源模式宽（向下取整，64 位中间量）。
    // 平面目标矩形铺满源模式时换算结果就是缩放计划的矩形。
    Out->DstLeft = (int32_t)((int64_t)Rec->Plan.DstX + ((int64_t)P->DstLeft * (int64_t)Rec->Plan.DstW) / (int64_t)Rec->SrcW);
    Out->DstTop = (int32_t)((int64_t)Rec->Plan.DstY + ((int64_t)P->DstTop * (int64_t)Rec->Plan.DstH) / (int64_t)Rec->SrcH);
    Out->DstRight = (int32_t)((int64_t)Rec->Plan.DstX + ((int64_t)P->DstRight * (int64_t)Rec->Plan.DstW) / (int64_t)Rec->SrcW);
    Out->DstBottom = (int32_t)((int64_t)Rec->Plan.DstY + ((int64_t)P->DstBottom * (int64_t)Rec->Plan.DstH) / (int64_t)Rec->SrcH);
    DstW = (int64_t)Out->DstRight - Out->DstLeft;
    DstH = (int64_t)Out->DstBottom - Out->DstTop;
  } else {
    Out->ScreenW = ModeW;
    Out->ScreenH = ModeH;
    Out->DstLeft = P->DstLeft;
    Out->DstTop = P->DstTop;
    Out->DstRight = P->DstRight;
    Out->DstBottom = P->DstBottom;
  }
  Out->ModeX = ((uint64_t)Out->SrcW == (uint64_t)DstW) ? RKG_DISP_SCALE_MODE_NONE
               : ((Out->SrcW < (uint32_t)DstW) ? RKG_DISP_SCALE_MODE_UP : RKG_DISP_SCALE_MODE_DOWN);
  Out->ModeY = ((uint64_t)Out->SrcH == (uint64_t)DstH) ? RKG_DISP_SCALE_MODE_NONE
               : ((Out->SrcH < (uint32_t)DstH) ? RKG_DISP_SCALE_MODE_UP : RKG_DISP_SCALE_MODE_DOWN);
  Out->FactorX = RkgDispCalcScaleFactor(Out->ModeX, Out->SrcW, (uint32_t)DstW);
  Out->FactorY = RkgDispCalcScaleFactor(Out->ModeY, Out->SrcH, (uint32_t)DstH);
  // 整幅 1:1：源矩形是整幅分配、目标矩形铺满源模式（按平面的矩形判，与复合无关）。等同现行的整幅扫，
  // 翻页仍按窗口几何记录写。带记录时整幅 1:1 的屏上目标矩形就是缩放计划的矩形。
  Out->Whole = (P->SrcLeft == 0 && P->SrcTop == 0 && Out->SrcW == P->AllocWidth && Out->SrcH == P->AllocHeight &&
                P->DstLeft == 0 && P->DstTop == 0 &&
                (uint64_t)(P->DstRight - P->DstLeft) == (uint64_t)ModeW &&
                (uint64_t)(P->DstBottom - P->DstTop) == (uint64_t)ModeH) ? 1u : 0u;
}

// 把 MPO 平面的纯结构交给共用的路径换算，再填回同一类型。层 0 不走这里：它已有自己的复合几何与桌面写表。
uint32_t
RkgDispCalcMpoOverlayPath (const RKG_DISP_MPO_PLANE_IN *P, const RKG_DISP_WIN_GEOM *Rec,
                           uint32_t ModeW, uint32_t ModeH, RKG_DISP_MPO_PLANE_IN *Out,
                           uint32_t *ScreenW, uint32_t *ScreenH)
{
  RKG_DISP_MPO_PATH_IN  In = { 0u };
  RKG_DISP_MPO_PATH_OUT Mapped;
  static const RKG_DISP_MPO_PLANE_IN ZeroPlane = { 0u };
  uint32_t              R;

  if (Out == NULL) {
    return RKG_DISP_MPO_PATH_REJ_PARAM;
  }
  if (ScreenW != NULL) {
    *ScreenW = ModeW;
  }
  if (ScreenH != NULL) {
    *ScreenH = ModeH;
  }
  if (P == NULL) {
    *Out = ZeroPlane;
    return RKG_DISP_MPO_PATH_REJ_PARAM;
  }
  *Out = *P;
  In.Src.Left = P->SrcLeft;
  In.Src.Top = P->SrcTop;
  In.Src.Right = P->SrcRight;
  In.Src.Bottom = P->SrcBottom;
  In.Dst.Left = P->DstLeft;
  In.Dst.Top = P->DstTop;
  In.Dst.Right = P->DstRight;
  In.Dst.Bottom = P->DstBottom;
  In.Clip.Left = P->ClipLeft;
  In.Clip.Top = P->ClipTop;
  In.Clip.Right = P->ClipRight;
  In.Clip.Bottom = P->ClipBottom;
  In.FlipVertical = P->FlipFlags & RKG_DISP_MPO_FLIP_VERTICAL;
  In.ModeW = ModeW;
  In.ModeH = ModeH;
  In.Geom = Rec;
  R = RkgDispCalcMpoPathMap(&In, &Mapped);
  if (R == RKG_DISP_MPO_PATH_REJ_PARAM) {
    return R;                                  // 保留原矩形，后续原写表按既有字段拒绝
  }
  Out->SrcLeft = Mapped.Src.Left;
  Out->SrcTop = Mapped.Src.Top;
  Out->SrcRight = Mapped.Src.Right;
  Out->SrcBottom = Mapped.Src.Bottom;
  Out->DstLeft = Mapped.Dst.Left;
  Out->DstTop = Mapped.Dst.Top;
  Out->DstRight = Mapped.Dst.Right;
  Out->DstBottom = Mapped.Dst.Bottom;
  if (ScreenW != NULL) {
    *ScreenW = Mapped.ScreenW;
  }
  if (ScreenH != NULL) {
    *ScreenH = Mapped.ScreenH;
  }
  return R;
}

static const RKG_DISP_WIN_GEOM      RkgDispMpoZeroWinGeom  = { 0u };
static const RKG_DISP_MPO_CL_IN     RkgDispMpoZeroClIn     = { 0u };
static const RKG_DISP_MPO_CL_AFBC_IN RkgDispMpoZeroClAfbcIn = { 0u };

void
RkgDispCalcMpoLayer0WinIn (const RKG_DISP_MPO_LAYER0_GEOM *L0, uint32_t Format, uint32_t Pitch,
                           RKG_DISP_WIN_GEOM *Geom, RKG_DISP_MPO_CL_IN *Cl, RKG_DISP_MPO_CL_AFBC_IN *Af)
{
  if (Geom != NULL) {
    *Geom = RkgDispMpoZeroWinGeom;
  }
  if (Cl != NULL) {
    *Cl = RkgDispMpoZeroClIn;
  }
  if (Af != NULL) {
    *Af = RkgDispMpoZeroClAfbcIn;
  }
  if (L0 == NULL) {
    return;
  }
  if (Geom != NULL) {
    // Esmart 桌面窗口的 11 笔写表直接收窗口几何：源是复合几何的源矩形（写表从分配首地址起扫，核对已在
    // 矩形判据里要求源左上为 0），目标矩形与因子取复合结果，不隔行取。
    Geom->SrcW = L0->SrcW;
    Geom->SrcH = L0->SrcH;
    Geom->Pitch = Pitch;
    Geom->DstW = L0->ScreenW;
    Geom->DstH = L0->ScreenH;
    Geom->Plan.Result = RKG_DISP_SCALE_OK;
    Geom->Plan.DstX = (uint32_t)L0->DstLeft;
    Geom->Plan.DstY = (uint32_t)L0->DstTop;
    Geom->Plan.DstW = (uint32_t)(L0->DstRight - L0->DstLeft);
    Geom->Plan.DstH = (uint32_t)(L0->DstBottom - L0->DstTop);
    Geom->Plan.FactorX = L0->FactorX;
    Geom->Plan.FactorY = L0->FactorY;
    Geom->Plan.ModeX = L0->ModeX;
    Geom->Plan.ModeY = L0->ModeY;
    Geom->Plan.Skip = RKG_DISP_SCALE_SKIP_NONE;
  }
  if (Cl != NULL) {
    Cl->Format = Format;
    Cl->Pitch = Pitch;
    Cl->ScreenW = L0->ScreenW;
    Cl->ScreenH = L0->ScreenH;
    Cl->SrcLeft = L0->SrcLeft;                    // 源矩形按原样：扫描地址 = Pa + 源上 × 行距 + 源左 × 4
    Cl->SrcTop = L0->SrcTop;
    Cl->SrcRight = L0->SrcLeft + (int32_t)L0->SrcW;
    Cl->SrcBottom = L0->SrcTop + (int32_t)L0->SrcH;
    Cl->DstLeft = L0->DstLeft;
    Cl->DstTop = L0->DstTop;
    Cl->DstRight = L0->DstRight;
    Cl->DstBottom = L0->DstBottom;
  }
  if (Af != NULL) {
    Af->Format = Format;
    Af->SrcLeft = L0->SrcLeft;                    // 源左上由写表写进 AFBCD_PIC_OFFSET
    Af->SrcTop = L0->SrcTop;
    Af->SrcW = L0->SrcW;
    Af->SrcH = L0->SrcH;
    Af->ScreenW = L0->ScreenW;
    Af->ScreenH = L0->ScreenH;
    Af->DstLeft = L0->DstLeft;
    Af->DstTop = L0->DstTop;
    Af->DstRight = L0->DstRight;
    Af->DstBottom = L0->DstBottom;
  }
}

// 层 0 的矩形判据。源矩形在分配之内；AFBC 分配另按 RkgDispMpoAfbcSource 的两条判（越出分配、隔行取时源的顶边，
// 与写表同一个函数）；线性分配不加对齐要求以外的限制，但 Esmart 桌面窗口的写表从分配首地址起扫，源矩形的左、上
// 必须是 0；目标矩形在本源模式之内（可以不铺满，之外由端口背景色填——本口 DSP_BG 点亮时按线路编码写黑：
// RGB 0、YCbCr 0x20010200）；不翻转。整幅分配不再要求等于模式：分配小于模式且目标铺满时按放大判（倍率走写表与缩小两条）。
// 返回 1 = 合；返回 0 时 Field/Value/Why 是第一个不合的字段、取值与原因。
static uint32_t
RkgDispMpoLayer0Rects (const RKG_DISP_MPO_PLANE_IN *P, uint32_t Cl, uint32_t ModeW, uint32_t ModeH,
                       uint32_t *Field, uint32_t *Value, const char **Why)
{
  RKG_DISP_MPO_AFBC_SRC AfSrc;
  int64_t               SrcW = (int64_t)P->SrcRight - P->SrcLeft;
  int64_t               SrcH = (int64_t)P->SrcBottom - P->SrcTop;

  *Field = RKG_DISP_MPO_F_NONE;
  *Value = 0u;
  *Why = "the layer 0 source rectangle must be non-empty and inside the allocation";
  if (P->SrcLeft < 0) {
    *Field = RKG_DISP_MPO_F_SRC_LEFT;
    *Value = (uint32_t)P->SrcLeft;
  } else if (P->SrcTop < 0) {
    *Field = RKG_DISP_MPO_F_SRC_TOP;
    *Value = (uint32_t)P->SrcTop;
  } else if (SrcW <= 0 || (int64_t)P->SrcRight > (int64_t)P->AllocWidth) {
    *Field = RKG_DISP_MPO_F_SRC_RIGHT;
    *Value = (uint32_t)P->SrcRight;
  } else if (SrcH <= 0 || (int64_t)P->SrcBottom > (int64_t)P->AllocHeight) {
    *Field = RKG_DISP_MPO_F_SRC_BOTTOM;
    *Value = (uint32_t)P->SrcBottom;
  } else if (P->Layout == RKG_DISP_MPO_LAYOUT_AFBC &&
             RkgDispMpoAfbcSource(P->SrcLeft, P->SrcTop, (uint32_t)SrcW, (uint32_t)SrcH, P->AllocWidth,
                                  P->AllocHeight, RKG_DISP_SCALE_SKIP_NONE, &AfSrc) == 0u) {
    *Field = AfSrc.Field;
    *Value = AfSrc.Value;
    *Why = AfSrc.Why;
  } else if (Cl == 0u && P->SrcLeft != 0) {
    // Esmart 桌面窗口的写表（11 笔）从分配首地址起扫，表达不了源矩形偏移
    *Field = RKG_DISP_MPO_F_SRC_LEFT;
    *Value = (uint32_t)P->SrcLeft;
    *Why = "the esmart desktop window scans from the allocation origin: the layer 0 source rectangle must start at (0, 0)";
  } else if (Cl == 0u && P->SrcTop != 0) {
    *Field = RKG_DISP_MPO_F_SRC_TOP;
    *Value = (uint32_t)P->SrcTop;
    *Why = "the esmart desktop window scans from the allocation origin: the layer 0 source rectangle must start at (0, 0)";
  } else if (P->DstLeft < 0 || P->DstRight <= P->DstLeft || (int64_t)P->DstRight > (int64_t)ModeW) {
    *Field = RKG_DISP_MPO_F_DST_RIGHT;
    *Value = (P->DstLeft < 0) ? (uint32_t)P->DstLeft : (uint32_t)P->DstRight;
    *Why = "the layer 0 destination rectangle must be inside the source mode";
  } else if (P->DstTop < 0 || P->DstBottom <= P->DstTop || (int64_t)P->DstBottom > (int64_t)ModeH) {
    *Field = RKG_DISP_MPO_F_DST_BOTTOM;
    *Value = (P->DstTop < 0) ? (uint32_t)P->DstTop : (uint32_t)P->DstBottom;
    *Why = "the layer 0 destination rectangle must be inside the source mode";
  } else if (P->FlipFlags != 0u) {
    *Field = RKG_DISP_MPO_F_FLIP;
    *Value = P->FlipFlags;
    *Why = "the layer 0 desktop window does not flip";
  } else {
    *Why = NULL;
    return 1u;
  }
  return 0u;
}

// 带合成后参数时层 0 的几何（P 是折算后的平面）。虚拟模式下桌面只占分配的一块（开发板实测：桌面 1280×720 时
// dwm 的共享主表面仍按源模式 1920×1080 分配），折算后桌面窗口要扫分配里的源矩形、放大到折算后的目标矩形。
// 条件：源矩形非空且在分配之内（AFBC 另按 RkgDispMpoAfbcSource 判越出分配与隔行取的顶边）；目标矩形非空；不翻转；
// 放大不超过桌面窗口的上限（Cluster 4 倍、Esmart 8 倍）。缩小与拉伸质量由核对后面的公共两条判。
// 返回 1 = 合；返回 0 时 Field/Value/Why 是第一个不合的字段、取值与原因。
static uint32_t
RkgDispMpoLayer0FoldRect (const RKG_DISP_MPO_PLANE_IN *P, uint32_t Cl, uint32_t *Field, uint32_t *Value,
                          const char **Why)
{
  RKG_DISP_MPO_AFBC_SRC AfSrc;
  uint64_t              Limit = (Cl != 0u) ? RKG_DISP_MPO_CL_SCALE_MAX : 8u;
  int64_t               SrcW = (int64_t)P->SrcRight - P->SrcLeft;
  int64_t               SrcH = (int64_t)P->SrcBottom - P->SrcTop;
  int64_t               DstW = (int64_t)P->DstRight - P->DstLeft;
  int64_t               DstH = (int64_t)P->DstBottom - P->DstTop;

  *Field = RKG_DISP_MPO_F_NONE;
  *Value = 0u;
  *Why = "layer 0 with post composition: the source rectangle must be non-empty and inside the allocation";
  if (P->SrcLeft < 0) {
    *Field = RKG_DISP_MPO_F_SRC_LEFT;
    *Value = (uint32_t)P->SrcLeft;
  } else if (P->SrcTop < 0) {
    *Field = RKG_DISP_MPO_F_SRC_TOP;
    *Value = (uint32_t)P->SrcTop;
  } else if (SrcW <= 0 || (int64_t)P->SrcRight > (int64_t)P->AllocWidth) {
    *Field = RKG_DISP_MPO_F_SRC_RIGHT;
    *Value = (uint32_t)P->SrcRight;
  } else if (SrcH <= 0 || (int64_t)P->SrcBottom > (int64_t)P->AllocHeight) {
    *Field = RKG_DISP_MPO_F_SRC_BOTTOM;
    *Value = (uint32_t)P->SrcBottom;
  } else if (P->Layout == RKG_DISP_MPO_LAYOUT_AFBC &&
             RkgDispMpoAfbcSource(P->SrcLeft, P->SrcTop, (uint32_t)SrcW, (uint32_t)SrcH, P->AllocWidth,
                                  P->AllocHeight, RKG_DISP_SCALE_SKIP_NONE, &AfSrc) == 0u) {
    *Field = AfSrc.Field;
    *Value = AfSrc.Value;
    *Why = AfSrc.Why;
  } else if (DstW <= 0) {
    *Field = RKG_DISP_MPO_F_DST_RIGHT;
    *Value = (uint32_t)P->DstRight;
    *Why = "layer 0 with post composition: the folded destination rectangle is empty";
  } else if (DstH <= 0) {
    *Field = RKG_DISP_MPO_F_DST_BOTTOM;
    *Value = (uint32_t)P->DstBottom;
    *Why = "layer 0 with post composition: the folded destination rectangle is empty";
  } else if (P->FlipFlags != 0u) {
    *Field = RKG_DISP_MPO_F_FLIP;
    *Value = P->FlipFlags;
    *Why = "layer 0 with post composition: the desktop window does not flip";
  } else if ((uint64_t)DstW > (uint64_t)SrcW * Limit) {
    *Field = RKG_DISP_MPO_F_SCALE;
    *Value = RkgDispMpoScaleMilli((uint32_t)DstW, (uint32_t)SrcW);
    *Why = "layer 0 with post composition: the folded stretch exceeds the desktop window limit";
  } else if ((uint64_t)DstH > (uint64_t)SrcH * Limit) {
    *Field = RKG_DISP_MPO_F_SCALE;
    *Value = RkgDispMpoScaleMilli((uint32_t)DstH, (uint32_t)SrcH);
    *Why = "layer 0 with post composition: the folded stretch exceeds the desktop window limit";
  } else {
    *Why = NULL;
    return 1u;
  }
  return 0u;
}

// 层 0 在一笔翻页里的写法（判据见 dispout_mpo.h）。记录读不完整、没有记录、描述提交号换了、布局/格式/行距换了
// 都算"不同"；带缩放的几何按原始矩形比（WantSeq 相同意味着窗口几何记录没换过，复合结果因此相同）。
uint32_t
RkgDispCalcMpoLayer0How (const RKG_DISP_MPO_L0_REC *Rec, uint32_t SeqOk, int32_t WantSeq, uint32_t Layout,
                         uint32_t Format, uint32_t Pitch, uint32_t Whole, const RKG_DISP_MPO_PLANE_IN *P)
{
  static const RKG_DISP_MPO_L0_REC Zero = { 0u };

  if (Rec == NULL || SeqOk == 0u) {
    return RKG_DISP_MPO_L0_SCALE;                 // 没有记录可对：第一次翻页写整张表
  }
  if (Rec->Valid == 0u || Rec->WantSeq != WantSeq || Rec->Whole != Whole ||
      Rec->Layout != Layout || Rec->Format != Format || Rec->Pitch != Pitch) {
    return (Whole != 0u) ? RKG_DISP_MPO_L0_RECORD : RKG_DISP_MPO_L0_SCALE;
  }
  if (Whole != 0u) {
    return RKG_DISP_MPO_L0_ADDR;                  // 整幅 1:1：映射由窗口几何记录定，WantSeq 相同即相同
  }
  if (P == NULL) {
    return RKG_DISP_MPO_L0_SCALE;                 // 记录是带缩放的，这一笔却没有平面矩形：不同
  }
  if (Rec->SrcLeft == P->SrcLeft && Rec->SrcTop == P->SrcTop &&
      Rec->SrcW == (uint32_t)(P->SrcRight - P->SrcLeft) && Rec->SrcH == (uint32_t)(P->SrcBottom - P->SrcTop) &&
      Rec->DstLeft == P->DstLeft && Rec->DstTop == P->DstTop &&
      Rec->DstW == (uint32_t)(P->DstRight - P->DstLeft) && Rec->DstH == (uint32_t)(P->DstBottom - P->DstTop)) {
    return RKG_DISP_MPO_L0_ADDR;
  }
  return RKG_DISP_MPO_L0_SCALE;
}

// 一轴的倍率有没有超过上限（Esmart 的桌面写表不核倍率，试算在这里按 Esmart 的上限判；Cluster 的 1/4～4
// 由写表判，两个上限与 RkgDispCalcScaleAxisOk、RkgDispMpoClScaleAxis 同一套算式）。
static uint32_t
RkgDispMpoLayer0ScaleOk (uint32_t Src, uint32_t Dst, uint32_t Limit)
{
  uint64_t Big = (Src > Dst) ? (uint64_t)Src : (uint64_t)Dst;
  uint64_t Small = (Src > Dst) ? (uint64_t)Dst : (uint64_t)Src;

  return (Big <= Small * (uint64_t)Limit) ? 1u : 0u;
}

// 层 0 倍率越界时报的倍率（1/1000）：按复合后的矩形算两个轴，X 轴超出本类窗口上限时报 X，否则报 Y
// （与叠加平面的 RkgDispMpoClipScaleMilli 同一口径；层 0 的复合目标矩形整个在本口有效区内，不再裁剪）。
static uint32_t
RkgDispMpoLayer0ScaleMilli (const RKG_DISP_MPO_LAYER0_GEOM *L0, uint32_t Cl)
{
  uint64_t Limit = (Cl != 0u) ? RKG_DISP_MPO_CL_SCALE_MAX : 8u;
  uint32_t Src[2];
  uint32_t Dst[2];
  uint32_t Milli[2];
  uint32_t a;

  Src[0] = L0->SrcW;
  Dst[0] = (uint32_t)(L0->DstRight - L0->DstLeft);
  Src[1] = L0->SrcH;
  Dst[1] = (uint32_t)(L0->DstBottom - L0->DstTop);
  for (a = 0u; a < 2u; a++) {
    Milli[a] = (Src[a] != 0u && Dst[a] != 0u) ? RkgDispMpoScaleMilli(Dst[a], Src[a]) : 0u;
  }
  if ((uint64_t)Milli[0] > Limit * 1000u || (uint64_t)Milli[0] * Limit < 1000u) {
    return Milli[0];
  }
  return Milli[1];
}

// 层 0（桌面窗口）的写表：核对试算与翻页排表共用同一个函数、同一张表（见 dispout_mpo.h 的说明）。
// Esmart 桌面：行距与地址先按桌面写表的同一组判据预核（桌面写表对行距与地址的拒绝不分字段），倍率按
// 1/8～8 判，再按复合几何排 11 笔；Cluster 按布局选线性 13 笔或 AFBC 20 笔，拒绝码经与叠加平面相同的
// 映射分辨成字段（AFBC 的源矩形拒因由写表与核对共用的函数给出更具体的原因）。
uint32_t
RkgDispMpoLayer0Table (const RKG_DISP_MPO_LAYER0_TABLE_IN *In, RKG_DISP_MPO_OV_PLAN *Plan,
                       uint32_t *Kind, uint32_t *Field, int32_t *Value)
{
  static const RKG_DISP_MPO_WIN_PLAN ZeroWinPlan = { 0u };
  static const RKG_DISP_MPO_WIN_IN   ZeroWinIn = { 0u };
  static const RKG_DISP_MPO_CL_PLAN  ZeroClPlanL0 = { 0u };
  RKG_DISP_WIN_GEOM       Geom;
  RKG_DISP_MPO_CL_IN      Cl;
  RKG_DISP_MPO_CL_AFBC_IN Af;
  RKG_DISP_MPO_WIN_IN     Es;
  RKG_DISP_MPO_AFBC_SRC   AfSrc;
  uint32_t                Bus = 0u;
  uint32_t                YrgbId = 0u;
  uint32_t                UvId = 0u;
  uint32_t                N;
  uint32_t                R;

  *Kind = RKG_DISP_MPO_KIND_ESMART;
  *Field = RKG_DISP_MPO_WF_NONE;
  *Value = 0;
  if (In == NULL || In->L0 == NULL || Plan == NULL) {
    *Field = RKG_DISP_MPO_WF_WINDOW;
    return RKG_DISP_MPO_FL_WINPLAN;
  }
  if (RkgDispCalcMpoWinIsCluster(In->Window) == 0u) {
    // ---- Esmart 桌面窗口：只扫线性（AFBC 的平面在核对的窗口判据里已拒，到不了这里）----
    *Kind = RKG_DISP_MPO_KIND_ESMART;
    if (In->Pitch == 0u || (In->Pitch & 3u) != 0u ||
        (uint64_t)In->Pitch < (uint64_t)In->L0->SrcW * 4u || In->Pitch > 0xFFFFu * 4u) {
      // 行距为 0、不是 4 的倍数、装不下一行或超过 VIR 的 16 位（RkgDispCalcLayerWindowWrites 的同一组判据，
      // 先在这里分辨出字段）
      Plan->E = ZeroWinPlan;
      *Field = RKG_DISP_MPO_WF_PITCH;
      *Value = (int32_t)In->Pitch;
      return RKG_DISP_MPO_FL_WINPLAN;
    }
    if (In->Pa == 0u || (In->Pa & RKG_DISP_PA_PAGE_MASK) != 0u || In->Pa >= RKG_DISP_PA_MAX) {
      Plan->E = ZeroWinPlan;
      *Field = RKG_DISP_MPO_WF_PA;
      *Value = (int32_t)(uint32_t)In->Pa;
      return RKG_DISP_MPO_FL_WINPLAN;
    }
    if (RkgDispMpoLayer0ScaleOk(In->L0->SrcW, (uint32_t)(In->L0->DstRight - In->L0->DstLeft), 8u) == 0u ||
        RkgDispMpoLayer0ScaleOk(In->L0->SrcH, (uint32_t)(In->L0->DstBottom - In->L0->DstTop), 8u) == 0u) {
      Plan->E = ZeroWinPlan;
      *Field = RKG_DISP_MPO_WF_SCALE;
      *Value = (int32_t)RkgDispCalcScaleFactor(RKG_DISP_SCALE_MODE_DOWN, In->L0->SrcW,
                                               (uint32_t)(In->L0->DstRight - In->L0->DstLeft));
      return RKG_DISP_MPO_FL_WINPLAN;
    }
    RkgDispCalcMpoLayer0WinIn(In->L0, In->Format, In->Pitch, &Geom, NULL, NULL);
    // 横向放大的滤波按层 0 的拉伸质量选（竖向与缩小双线性，见 RkgDispCalcMpoSclFilter）；别的调用方按缺省的双线性写
    N = RkgDispCalcLayerWindowWritesFilter(In->Window, In->Pa, &Geom,
                                           RkgDispCalcMpoSclFilter(In->L0->ModeX, 1u, In->StretchQuality),
                                           Plan->E.W, RKG_DISP_MPO_WIN_WRITES);
    if (N == 0u || N > RKG_DISP_MPO_WIN_WRITES) {
      Plan->E = ZeroWinPlan;
      *Field = RKG_DISP_MPO_WF_SRC_W;            // 行距与地址已在上面分辨过：剩下是几何不合格
      *Value = (int32_t)In->L0->SrcW;
      return RKG_DISP_MPO_FL_WINPLAN;
    }
    Plan->E.Writes = N;
    return RKG_DISP_MPO_FL_OK;
  }
  // ---- Cluster 桌面窗口：按布局选线性 13 笔或 AFBC 20 笔 ----
  if (RkgDispCalcMpoWinIds(In->Window, &Bus, &YrgbId, &UvId) == 0u) {
    Plan->C = ZeroClPlanL0;
    *Field = RKG_DISP_MPO_WF_WINDOW;
    *Value = (int32_t)In->Window;
    return RKG_DISP_MPO_FL_WINPLAN;
  }
  // 字段分辨用的叠加写表入参（源与目标矩形、屏宽高、行距、地址照填，窗口与读通道号由写表自己核）
  Es = ZeroWinIn;
  Es.Window = In->Window;
  Es.Format = In->Format;
  Es.YrgbId = YrgbId;
  Es.UvId = UvId;
  Es.Bus = Bus;
  Es.Pitch = In->Pitch;
  Es.ScreenW = In->L0->ScreenW;
  Es.ScreenH = In->L0->ScreenH;
  Es.SrcLeft = In->L0->SrcLeft;
  Es.SrcTop = In->L0->SrcTop;
  Es.SrcRight = In->L0->SrcLeft + (int32_t)In->L0->SrcW;
  Es.SrcBottom = In->L0->SrcTop + (int32_t)In->L0->SrcH;
  Es.DstLeft = In->L0->DstLeft;
  Es.DstTop = In->L0->DstTop;
  Es.DstRight = In->L0->DstRight;
  Es.DstBottom = In->L0->DstBottom;
  Es.Pa = In->Pa;
  Es.Layout = In->Layout;
  Es.BufW = In->BufW;
  Es.BufH = In->BufH;
  if (In->Layout == RKG_DISP_MPO_LAYOUT_AFBC) {
    *Kind = RKG_DISP_MPO_KIND_AFBC;
    RkgDispCalcMpoLayer0WinIn(In->L0, In->Format, In->Pitch, NULL, NULL, &Af);
    Af.Window = In->Window;
    Af.YrgbId = YrgbId;
    Af.UvId = UvId;
    Af.BufW = In->BufW;
    Af.BufH = In->BufH;
    Af.Pa = In->Pa;
    Af.SysStatus0 = In->SysStatus0;
    // 不传隔行取的档位：隔行取只在竖向缩小 2 倍以上出现，核对先拒缩小（本函数由核对试算与翻页共用，两处都到不了
    // 带档位的平面），带缩放的层 0 也不隔行取。
    Af.Skip = 0u;
    Af.CscWrite = 0u;                             // 转换位由翻页按本口编码并入（RkgDispCalcWinTableYuv）
    R = RkgDispCalcMpoClusterAfbcWrites(&Af, &Plan->A);
    if (R == RKG_DISP_MPO_CL_OK) {
      return RKG_DISP_MPO_FL_OK;
    }
    if (R == RKG_DISP_MPO_CL_REJ_POWER) {
      *Field = RKG_DISP_MPO_WF_POWER;
      *Value = (int32_t)Plan->A.Power;
    } else if (R == RKG_DISP_MPO_CL_REJ_LAYOUT) {
      *Field = RKG_DISP_MPO_WF_ALLOC;
      *Value = (int32_t)In->L0->SrcW;
      if (RkgDispMpoAfbcSource(Af.SrcLeft, Af.SrcTop, Af.SrcW, Af.SrcH, Af.BufW, Af.BufH, Af.Skip, &AfSrc) == 0u) {
        *Value = (int32_t)AfSrc.Value;
        switch (AfSrc.Field) {
          case RKG_DISP_MPO_F_SRC_LEFT:     *Field = RKG_DISP_MPO_WF_SRC_LEFT; break;
          case RKG_DISP_MPO_F_SRC_TOP:      *Field = RKG_DISP_MPO_WF_SRC_TOP; break;
          case RKG_DISP_MPO_F_AFBC_TOP_GT4: *Field = RKG_DISP_MPO_WF_SRC_TOP; break;
          case RKG_DISP_MPO_F_AFBC_TOP_GT2: *Field = RKG_DISP_MPO_WF_SRC_TOP; break;
          default: break;                       // 越出分配或分配宽或高为 0：字段写分配与源矩形不符
        }
      }
    } else {
      (void)RkgDispCalcMpoWinRejectField(&Es, RkgDispMpoClToWinResult(R), Field, Value);
    }
    return RKG_DISP_MPO_FL_WINPLAN;
  }
  *Kind = RKG_DISP_MPO_KIND_CL;
  RkgDispCalcMpoLayer0WinIn(In->L0, In->Format, In->Pitch, NULL, &Cl, NULL);
  Cl.Window = In->Window;
  Cl.YrgbId = YrgbId;
  Cl.UvId = UvId;
  Cl.BufW = In->BufW;
  Cl.BufH = In->BufH;
  Cl.Pa = In->Pa;
  Cl.SysStatus0 = In->SysStatus0;
  // 同上：不传隔行取的档位（隔行取只在缩小 2 倍以上出现，核对先拒缩小）。
  Cl.Skip = 0u;
  Cl.CscWrite = 0u;                             // 转换位由翻页按本口编码并入（RkgDispCalcWinTableYuv）
  R = RkgDispCalcMpoClusterOpenWrites(&Cl, &Plan->C);
  if (R == RKG_DISP_MPO_CL_OK) {
    return RKG_DISP_MPO_FL_OK;
  }
  if (R == RKG_DISP_MPO_CL_REJ_POWER) {
    *Field = RKG_DISP_MPO_WF_POWER;
    *Value = (int32_t)Plan->C.Power;
  } else {
    (void)RkgDispCalcMpoWinRejectField(&Es, RkgDispMpoClToWinResult(R), Field, Value);
  }
  return RKG_DISP_MPO_FL_WINPLAN;
}

uint32_t
RkgDispCalcMpoCheck3 (const RKG_DISP_MPO_CHECK3_IN *In, RKG_DISP_MPO_CHECK3 *Out)
{
  const RKG_DISP_MPO_PLANE_IN    *P;
  const RKG_DISP_MPO_PLANE_IN    *RawP;
  const RKG_DISP_MPO_POOL        *Pool;
  const RKG_DISP_MPO_WIN         *PoolWin;
  const RKG_DISP_MPO_POSTCOMP_IN *Post;
  RKG_DISP_MPO_POSTCOMP_JUDGE     Pj = { 0u };
  RKG_DISP_MPO_PLANE_IN           Folded;
  RKG_DISP_MPO_PLANE_IN           Mapped;
  RKG_DISP_MPO_PLANE_IN           Pc;
  RKG_DISP_MPO_LS_PLANE           Ls[RKG_DISP_MPO_MAX_PLANES];
  RKG_DISP_MPO_LAYER_SET          Set;
  RKG_DISP_MPO_ASSIGN             Asg;
  RKG_DISP_MPO_WIN_IN             WinIn;
  RKG_DISP_MPO_YUV_FMT            YuvFmt;
  RKG_DISP_MPO_YUV_CSC_IN         CscIn;
  RKG_DISP_MPO_YUV_CSC            CscOut;
  RKG_DISP_MPO_OV_PLAN            Trial;
  RKG_DISP_MPO_AFBC_SRC           AfSrc;
  RKG_DISP_MPO_LAYER0_GEOM        L0Geom = { 0u };
  const char                     *L0Why;
  uint32_t                        MaxPlanes;
  uint32_t                        Yuv;
  uint32_t                        Cl;
  uint32_t                        Kind;
  uint32_t                        WField;
  int32_t                         WValue;
  uint32_t                        L0Field;
  uint32_t                        L0Value;
  uint32_t                        R;
  uint32_t                        SrcW;
  uint32_t                        SrcH;
  uint32_t                        DstW;
  uint32_t                        DstH;
  uint32_t                        PathW;
  uint32_t                        PathH;
  uint32_t                        PathR;
  uint32_t                        PlIdx;
  uint32_t                        i;

  if (Out == NULL) {
    return RKG_DISP_MPO_CHK_REJECT;
  }
  *Out = RkgDispMpoZeroCheck;
  if (In == NULL) {
    return RkgDispMpoReject(Out, 0u, RKG_DISP_MPO_F_PARAM, 0u, NULL);
  }
  Out->Source = In->Source;   // 拒绝日志要写源（分组核对也靠它报失败的源）
  if (In->Source >= RKG_DISP_MPO_SRC_COUNT) {
    return RkgDispMpoReject(Out, 0u, RKG_DISP_MPO_F_SOURCE, In->Source, NULL);
  }
  // 平面数为 0 是关平面翻页：不写任何窗口，继续扫上一帧（与第 1 版、第 3 版现有入口同一口径）
  if (In->PlaneCount == 0u) {
    Out->Result = RKG_DISP_MPO_CHK_OFF;
    return Out->Result;
  }
  if (In->PlaneCount > RKG_DISP_MPO_MAX_PLANES) {
    return RkgDispMpoReject(Out, 0u, RKG_DISP_MPO_F_COUNT, In->PlaneCount, NULL);
  }
  if (In->Planes == NULL) {
    return RkgDispMpoReject(Out, 0u, RKG_DISP_MPO_F_PARAM, In->PlaneCount, NULL);
  }
  // 合成后参数：恒等的一项等于没给。不恒等的先判这一项能否折算（翻转、旋转、空矩形、越出模式、缩小、超过 4 倍），
  // 不能就整次拒绝，取值与原因来自 RkgDispCalcMpoPostCompJudge；能就在下面逐平面折算后再判。
  Post = In->Post;
  if (Post != NULL && RkgDispCalcMpoPostCompIdentity(Post) != 0u) {
    Post = NULL;
  }
  if (Post != NULL) {
    Out->Folded = 1u;
    if (RkgDispCalcMpoPostCompJudge(Post, &Pj) != RKG_DISP_MPO_PCJ_OK) {
      return RkgDispMpoRejectWhy(Out, 0u, RKG_DISP_MPO_F_POST_COMP, Pj.Value, NULL,
                                 RkgDispCalcMpoPostCompJudgeName(Pj.Result));
    }
  }
  // 池没算过（开关关着）时按单平面接：系统要一个平面时走现有路径，与能力报的数一致
  Pool = In->Pool;
  MaxPlanes = (Pool != NULL && Pool->Planes != 0u) ? Pool->Planes : 1u;
  if (In->PlaneCount > MaxPlanes) {
    return RkgDispMpoReject(Out, 0u, RKG_DISP_MPO_F_POOL, MaxPlanes, NULL);
  }
  // 层号：与第 3 版翻页同一条规则（层号小于本口放行的平面数、同一层不出现两次），核对放行的组合翻页不会再按层号拒
  for (i = 0u; i < In->PlaneCount; i++) {
    Ls[i].LayerIndex = In->Planes[i].LayerIndex;
    Ls[i].Enabled = In->Planes[i].Enabled;
  }
  if (RkgDispCalcMpoLayerSet(Ls, In->PlaneCount, MaxPlanes, &Set) == RKG_DISP_MPO_CHK_REJECT) {
    return RkgDispMpoReject(Out, Set.Plane, Set.Field, Set.Value, &In->Planes[Set.Plane]);
  }
  // 叠加窗口按这一次调用分派（规则见 RkgDispCalcMpoAssign）：核对只有"没有"与"列出而开着"两种状态，调用之前所在的
  // 窗口一律 0。层 0 仍用池的桌面窗口。池没算过（开关关着）时不判窗口，层号上限已经把叠加层拒掉了。
  Asg.Result = RKG_DISP_MPO_AS_OK;
  if (Pool != NULL && Pool->Planes != 0u) {
    if (RkgDispCalcMpoAssignPlanes(Pool, In->Planes, In->PlaneCount, &Asg) != RKG_DISP_MPO_AS_OK) {
      // 失败的那一层在平面表里的序号：LayerSet 已经记下每一层的下标
      PlIdx = (Asg.Layer >= 1u && Asg.Layer <= RKG_DISP_MPO_AS_LAYERS) ? Set.Index[Asg.Layer] : 0u;
      if (PlIdx >= In->PlaneCount) {
        PlIdx = 0u;
      }
      Pc = In->Planes[PlIdx];
      Pc.Window = Asg.Value;                   // 日志的窗口写那个不合需要的窗口
      // 原因串拷进 Out：Asg 是本函数的局部变量，返回后指向它的指针就失效
      (void)RkgDispMpoReject(Out, PlIdx, Asg.Field, Asg.Value, &Pc);
      Out->Why = NULL;
      (void)RkgDispMpoAppend(Out->WhyText, 0u, (uint32_t)sizeof(Out->WhyText), Asg.Why);
      return Out->Result;
    }
  }

  for (i = 0u; i < In->PlaneCount; i++) {
    P = &In->Planes[i];
    // 关着的平面跳过：系统关一个叠加平面时给它 Enabled = 0，这一层不写窗口
    if (P->Enabled == 0u) {
      continue;
    }
    // 带合成后参数时平面要在 S 之内，之后各条都按折算后的平面判（拒绝时 Attr 也是折算后的平面）
    if (Post != NULL) {
      if (RkgDispCalcMpoPostCompFoldPlane(Post, P, &Folded) == 0u) {
        if (P->DstLeft < Post->SrcLeft || P->DstRight > Post->SrcRight) {
          return RkgDispMpoRejectWhy(Out, i, RKG_DISP_MPO_F_DST_RIGHT,
                                     (uint32_t)((P->DstLeft < Post->SrcLeft) ? P->DstLeft : P->DstRight), P,
                                     "the plane destination is outside the post composition source rectangle");
        }
        return RkgDispMpoRejectWhy(Out, i, RKG_DISP_MPO_F_DST_BOTTOM,
                                   (uint32_t)((P->DstTop < Post->SrcTop) ? P->DstTop : P->DstBottom), P,
                                   "the plane destination is outside the post composition source rectangle");
      }
      P = &Folded;
    }
    // 分派分到的窗口写进这一份平面副本：写表、窗口类别与拒绝日志都用它。池没算过（Mpo 0）时用调用方给的窗口
    // （层 0 的桌面窗口），叠加层在那条路上已被层号上限拒掉。
    Pc = *P;
    if (Pool != NULL && Pool->Planes != 0u) {
      // 层号与分到的窗口对得上：层 0 是桌面，层 1、层 2 是分派分到的那一项。平面表是驱动自己填的，对不上说明
      // 调用方与分派算的不一致（例如忘了按分派结果填窗口），当场拒，免得写错窗口。
      Pc.Window = (P->LayerIndex == 0u) ? Pool->Desktop.Win : Asg.Win[P->LayerIndex - 1u];
      if (P->Window != Pc.Window) {
        return RkgDispMpoReject(Out, i, RKG_DISP_MPO_F_WINDOW, P->Window, P);
      }
    }
    P = &Pc;
    // 窗口类别按分到的窗口算：池没算过（Mpo 0）时按调用方给的窗口，10 位 AFBC 桌面仍要能判。
    Cl = RkgDispCalcMpoWinIsCluster(P->Window);
    // 布局：分配快照只认线性与 AFBC。别的值不能猜成线性写下去（与桌面布局切换计划同一口径）。
    if (P->Layout != RKG_DISP_MPO_LAYOUT_LINEAR && P->Layout != RKG_DISP_MPO_LAYOUT_AFBC) {
      return RkgDispMpoRejectWhy(Out, i, RKG_DISP_MPO_F_LAYOUT, P->Layout, P,
                                 "the allocation layout is not linear or afbc");
    }
    // 格式：32 位 RGB 三种照旧。10 位（31）只在 Cluster 窗口且 AFBC 时放行；线性 31 与格式 35 扫不了，
    // 原因写 "10-bit linear cannot be scanned"。格式 35 只会来自内核自建的线性标准分配。
    // YUV（NV12、YUY2）只收叠加层：层 0 是桌面窗口，Esmart 桌面窗口的写表只按 32 位 RGB 填；P010 与其它 YUV
    // 四字符码按"格式"一条拒，P010 另给原因（样点是 16 位容器，Esmart 读不了）。
    Yuv = 0u;
    if (P->Format == RKG_DISP_MPO_FMT_A2B10G10R10) {
      if (P->Layout != RKG_DISP_MPO_LAYOUT_AFBC) {
        return RkgDispMpoRejectWhy(Out, i, RKG_DISP_MPO_F_FORMAT, P->Format, P,
                                   "10-bit linear cannot be scanned");
      }
      if (Cl == 0u) {
        return RkgDispMpoRejectWhy(Out, i, RKG_DISP_MPO_F_FORMAT, P->Format, P,
                                   "10-bit afbc needs a cluster window");
      }
    } else if (P->Format == RKG_DISP_MPO_FMT_A2R10G10B10) {
      return RkgDispMpoRejectWhy(Out, i, RKG_DISP_MPO_F_FORMAT, P->Format, P,
                                 "10-bit linear cannot be scanned");
    } else if (RkgDispCalcMpoYuvFormat(P->Format, &YuvFmt) != 0u) {
      if (P->LayerIndex == 0u) {
        return RkgDispMpoReject(Out, i, RKG_DISP_MPO_F_FORMAT, P->Format, P);
      }
      Yuv = 1u;
    } else if (P->Format == RKG_DISP_MPO_FMT_P010) {
      return RkgDispMpoRejectWhy(Out, i, RKG_DISP_MPO_F_FORMAT, P->Format, P, YuvFmt.Why);
    } else if (P->Format != RKG_DISP_FMT_A8R8G8B8 && P->Format != RKG_DISP_FMT_X8R8G8B8 &&
               P->Format != RKG_DISP_MPO_FMT_A8B8G8R8) {
      return RkgDispMpoReject(Out, i, RKG_DISP_MPO_F_FORMAT, P->Format, P);
    }
    // AFBC 只许 Cluster 窗口
    if (P->Layout == RKG_DISP_MPO_LAYOUT_AFBC && Cl == 0u) {
      return RkgDispMpoRejectWhy(Out, i, RKG_DISP_MPO_F_WINDOW, P->Window, P, "an afbc plane needs a cluster window");
    }
    // YUV 平面的分配必须在可扫描段（含第 2 段的那些分配）：写表按第 2 段的段地址换算物理地址，别的段换算不出来。
    // 取值写分配的段集合，日志看得出是哪一种分配。
    if (Yuv != 0u && P->SegScannable == 0u) {
      return RkgDispMpoRejectWhy(Out, i, RKG_DISP_MPO_F_ALLOC_SEGMENT, P->SegSet, P,
                                 "a yuv plane must be in a scanout segment");
    }
    // 旋转：线性窗口没有旋转位（旋转位在 Cluster 的 AFBC 解码寄存器里），只许恒等
    if (P->Rotation != RKG_DISP_MPO_ROT_IDENTITY) {
      return RkgDispMpoReject(Out, i, RKG_DISP_MPO_F_ROTATION, P->Rotation, P);
    }
    // 翻转：Esmart 只有垂直（CTRL1 bit31）；水平翻转的位同样在 AFBC 解码寄存器里。
    // Cluster 平面不许翻转：线性的翻转位都在 AFBC 解码寄存器里，垂直的也不收。
    if (Cl != 0u) {
      if (P->FlipFlags != 0u) {
        return RkgDispMpoReject(Out, i, RKG_DISP_MPO_F_FLIP, P->FlipFlags, P);
      }
    } else if ((P->FlipFlags & ~RKG_DISP_MPO_FLIP_VERTICAL) != 0u) {
      return RkgDispMpoReject(Out, i, RKG_DISP_MPO_F_FLIP, P->FlipFlags, P);
    }
    // 混合：不透明（0）与预乘 Alpha（1）。系统的 AlphaBlend 一律是预乘的，硬件按预乘配
    if (P->Blend != 0u && P->Blend != RKG_DISP_MPO_BLEND_ALPHA) {
      return RkgDispMpoReject(Out, i, RKG_DISP_MPO_F_BLEND, P->Blend, P);
    }
    // 颜色空间：RGB 平面必须等于本源的输出色彩空间（输出 0 收 0、输出 12 收 12；硬件没有色调映射，不做混用）。
    // YUV 平面改由矩阵选择判（RkgDispCalcMpoYuvCsc）：输出 0 收限幅或全幅的 BT.601 与限幅的 BT.709，输出 12 收
    // ST 2084 的 BT.2020；线路是 YCbCr 时平面的矩阵必须与线路相同才直通。拒绝的字段按不合的是平面的值还是本源的
    // 输出取（WhyCode）：输出色彩空间收不下 YUV 平面时字段与取值都是本源的输出色彩空间。
    CscOut.Result = RKG_DISP_MPO_YUV_OK;
    CscOut.Y2r = 0u;
    CscOut.Csc = 0u;
    CscOut.WhyCode = RKG_DISP_MPO_YUV_WHY_NONE;
    CscOut.Why = NULL;
    if (Yuv != 0u) {
      CscIn.ColorSpace = P->ColorSpace;
      CscIn.OutputColorSpace = In->OutputColorSpace;
      CscIn.Encoding = In->Encoding;
      CscIn.WireCsc = In->WireCsc;
      if (RkgDispCalcMpoYuvCsc(&CscIn, &CscOut) != RKG_DISP_MPO_YUV_OK) {
        if (CscOut.WhyCode == RKG_DISP_MPO_YUV_WHY_OUTPUT) {
          return RkgDispMpoRejectWhy(Out, i, RKG_DISP_MPO_F_OUTPUT_CS, In->OutputColorSpace, P, CscOut.Why);
        }
        return RkgDispMpoRejectWhy(Out, i, RKG_DISP_MPO_F_COLOR_SPACE, P->ColorSpace, P, CscOut.Why);
      }
    } else if (P->ColorSpace != In->OutputColorSpace) {
      return RkgDispMpoRejectWhy(Out, i, RKG_DISP_MPO_F_COLOR_SPACE, P->ColorSpace, P,
                                 "the plane color space must equal the output color space");
    }
    // SDR 白点：硬件调不了亮度，只许缺省的两个取值。0 是系统给普通 SDR 平面的缺省取值，文档原话是
    // "For SDR content, a value of 0 indicates that the driver should map sRGB 1.0 to the default value,
    // which is 80 nits"；HDR 平面也总是 0。1000 是本项目用户态驱动一直填的值，照旧放行。
    // 两个取值都不做亮度调整；别的值表示要把 SDR 白提到那个亮度，硬件做不到，拒
    // [SDK: d3dkmddi.h DXGK_MULTIPLANE_OVERLAY_ATTRIBUTES3.SDRWhiteLevel]。
    if (P->SdrWhiteLevel != RKG_DISP_MPO_SDR_WHITE_DEFAULT && P->SdrWhiteLevel != RKG_DISP_MPO_SDR_WHITE_UNSPECIFIED) {
      return RkgDispMpoReject(Out, i, RKG_DISP_MPO_F_SDR_WHITE, P->SdrWhiteLevel, P);
    }
    // ---- 几何 ----
    if (P->LayerIndex == 0u && Post != NULL) {
      // 带合成后参数的层 0：桌面窗口扫分配里的源矩形、放大到折算后的目标矩形（RkgDispMpoLayer0FoldRect）
      if (RkgDispMpoLayer0FoldRect(P, Cl, &L0Field, &L0Value, &L0Why) == 0u) {
        return RkgDispMpoRejectWhy(Out, i, L0Field, L0Value, P, L0Why);
      }
    } else if (P->LayerIndex == 0u) {
      // 层 0 是桌面窗口：可以只扫分配中的一块并放大（虚拟模式下系统就是这样让平面 0 自己把桌面放大到源模式）。
      // 矩形判据见 RkgDispMpoLayer0Rects；整幅 1:1（源整幅分配、目标铺满模式）照旧放行，翻页仍按窗口几何记录
      // 整幅扫。其余按复合后的几何判：先拒缩小（与第 11 条同一条能力限制，字段 scale factor (1/1000)），再经
      // 桌面窗口的写表试算（RkgDispMpoLayer0Table，与翻页同一张表），表拒即核对拒，原因取写表的字段名，
      // 倍率越界按 1/1000 报（口径与叠加平面相同）。复合几何交给后面两条公共判据（缩小与拉伸质量都按它判）。
      if (RkgDispMpoLayer0Rects(P, Cl, In->ModeWidth, In->ModeHeight, &L0Field, &L0Value, &L0Why) == 0u) {
        return RkgDispMpoRejectWhy(Out, i, L0Field, L0Value, P, L0Why);
      }
      RkgDispCalcMpoLayer0Geom(P, In->DeskGeom, In->ModeWidth, In->ModeHeight, &L0Geom);
      if (L0Geom.SrcW > (uint32_t)(L0Geom.DstRight - L0Geom.DstLeft)) {
        return RkgDispMpoReject(Out, i, RKG_DISP_MPO_F_SCALE,
                                RkgDispMpoScaleMilli((uint32_t)(L0Geom.DstRight - L0Geom.DstLeft), L0Geom.SrcW), P);
      }
      if (L0Geom.SrcH > (uint32_t)(L0Geom.DstBottom - L0Geom.DstTop)) {
        return RkgDispMpoReject(Out, i, RKG_DISP_MPO_F_SCALE,
                                RkgDispMpoScaleMilli((uint32_t)(L0Geom.DstBottom - L0Geom.DstTop), L0Geom.SrcH), P);
      }
      if (L0Geom.Whole == 0u) {
        RKG_DISP_MPO_LAYER0_TABLE_IN Tin;

        Tin.Window = P->Window;
        Tin.Format = P->Format;
        Tin.Layout = P->Layout;
        Tin.BufW = P->AllocWidth;
        Tin.BufH = P->AllocHeight;
        Tin.Pitch = P->Pitch;
        Tin.Pa = RKG_DISP_MPO_CHECK_PA;          // 地址在核对时还不知道，占位地址只让写表按几何判
        Tin.SysStatus0 = 0u;                     // 电源位按开着试算：电源域是写点读到的硬件现值
        Tin.StretchQuality = P->StretchQuality;  // 与翻页同一个来源：层 0 平面的属性
        Tin.L0 = &L0Geom;
        R = RkgDispMpoLayer0Table(&Tin, &Trial, &Kind, &WField, &WValue);
        if (R != RKG_DISP_MPO_FL_OK) {
          return RkgDispMpoRejectWhy(Out, i, RkgDispMpoWfToField(WField),
                                     (WField == RKG_DISP_MPO_WF_SCALE) ? RkgDispMpoLayer0ScaleMilli(&L0Geom, Cl)
                                                                       : (uint32_t)WValue,
                                     P, RkgDispCalcMpoWinFieldName(WField));
        }
      }
    } else {
      // 叠加层：先按 ClipRect 裁剪，再把源模式坐标换成这一口的有效区坐标；核对与翻页共用同一个路径函数。
      // 倍率越界不在这里提前返回：保留换算后的矩形继续试算原写表，拒绝字段、取值与平常路径逐项相同。
      PathW = In->ModeWidth;
      PathH = In->ModeHeight;
      if (Post == NULL) {
        RawP = P;
        PathR = RkgDispCalcMpoOverlayPath(P, In->DeskGeom, In->ModeWidth, In->ModeHeight, &Mapped, &PathW, &PathH);
        P = &Mapped;
        if (PathR == RKG_DISP_MPO_PATH_REJ_CLIP) {
          return RkgDispMpoRejectWhy(Out, i, RKG_DISP_MPO_F_DST_RIGHT, (uint32_t)RawP->ClipRight, RawP,
                                     RkgDispCalcMpoPathName(PathR));
        }
      }
      // 用翻页的同一张写表试算，表拒即核对拒，原因取表的字段（RkgDispMpoPlaneTable）。
      // 地址在核对时还不知道，用一个页对齐的占位地址；分配首地址能否换成 PA、整块是否在段内由翻页按段地址核。
      // 池的窗口给读通道号与总线号；线路编码只影响转换位的取值，不影响放不放行，按 RGB 试算。
      // 电源位按开着试算：电源域是写点读到的硬件现值，不是平面的属性。
      // AFBC 的源矩形规则先用写表同一个函数判（RkgDispMpoAfbcSource），拒绝时原因串更具体（越出分配还是隔行取的顶边不合）。
      // 叠加窗口不隔行取，档位传 0，与写表一侧的传法相同。
      if (P->Layout == RKG_DISP_MPO_LAYOUT_AFBC &&
          RkgDispMpoAfbcSource(P->SrcLeft, P->SrcTop,
                               (P->SrcRight > P->SrcLeft) ? (uint32_t)(P->SrcRight - P->SrcLeft) : 0u,
                               (P->SrcBottom > P->SrcTop) ? (uint32_t)(P->SrcBottom - P->SrcTop) : 0u,
                               P->AllocWidth, P->AllocHeight, RKG_DISP_SCALE_SKIP_NONE, &AfSrc) == 0u) {
        return RkgDispMpoRejectWhy(Out, i, AfSrc.Field, AfSrc.Value, P, AfSrc.Why);
      }
      // 分派分到的那一项给窗口、读通道号与总线号；YUV 的三项（色度起点、Y2R 与矩阵）由矩阵选择的结果补
      PoolWin = (P->LayerIndex >= 1u && P->LayerIndex <= RKG_DISP_MPO_AS_LAYERS) ? &Asg.Item[P->LayerIndex - 1u]
                                                                                : &Pool->Desktop;
      RkgDispCalcMpoPlaneWinIn(P, PoolWin, PathW, PathH, RKG_DISP_MPO_CHECK_PA, RKG_DISP_MPO_WIRE_RGB,
                               0u, &WinIn);
      WinIn.ChromaOffset = P->ChromaOffset;
      WinIn.Y2r = CscOut.Y2r;
      WinIn.YuvCsc = CscOut.Csc;
      R = RkgDispMpoPlaneTable(&WinIn, 0u, &Trial, &Kind, &WField, &WValue);
      if (R != RKG_DISP_MPO_FL_OK) {
        // 倍率越界按 1/1000 报（与核对的字段码同一口径），取写表先判的那个轴；其余字段原样报写表的取值。
        return RkgDispMpoRejectWhy(Out, i, RkgDispMpoWfToField(WField),
                                   (WField == RKG_DISP_MPO_WF_SCALE) ? RkgDispMpoClipScaleMilli(P, PathW, PathH, Cl)
                                                                     : (uint32_t)WValue,
                                   P, RkgDispCalcMpoWinFieldName(WField));
      }
    }
    if (P->LayerIndex == 0u && Post == NULL) {
      // 层 0（不带合成后参数）：缩小与拉伸质量按复合后的矩形判（核对与翻页对同一平面的复合几何相同）
      SrcW = L0Geom.SrcW;
      SrcH = L0Geom.SrcH;
      DstW = (uint32_t)(L0Geom.DstRight - L0Geom.DstLeft);
      DstH = (uint32_t)(L0Geom.DstBottom - L0Geom.DstTop);
    } else {
      SrcW = (uint32_t)(P->SrcRight - P->SrcLeft);  // 写表或层 0 的规则已判过宽高为正
      SrcH = (uint32_t)(P->SrcBottom - P->SrcTop);
      DstW = (uint32_t)(P->DstRight - P->DstLeft);
      DstH = (uint32_t)(P->DstBottom - P->DstTop);
    }
    // 缩小：能力报的缩小倍率是 1.0（RkgDispCalcMpoCaps），核对按同一个上限拒降采样；写表本身能缩到
    // 1/8（Esmart）与 1/4（Cluster），这一条是能力的限制，不是写表的限制。
    if (SrcW > DstW) {
      return RkgDispMpoReject(Out, i, RKG_DISP_MPO_F_SCALE, RkgDispMpoScaleMilli(DstW, SrcW), P);
    }
    if (SrcH > DstH) {
      return RkgDispMpoReject(Out, i, RKG_DISP_MPO_F_SCALE, RkgDispMpoScaleMilli(DstH, SrcH), P);
    }
    // 拉伸质量：缩放时收 1 与 2，不缩放（源与目标宽高都相等）时 0、1、2 都放行（1:1 下滤波档位不影响像素）。
    // 2（HIGH）是"硬件支持的最高档滤波" [SDK: d3dkmddi.h DXGK_MULTIPLANE_OVERLAY_STRETCH_QUALITY_HIGH]，写表按它扫：
    // Esmart 窗口的横向放大用双三次，Cluster 窗口的横向放大本来就由硬件固定双三次；竖向放大与两个缩小一律双线性。
    // 0 不在枚举里，缩放时仍拒；枚举之外的取值（3 起）照旧拒。拒绝时带出源与目标宽高，日志据此判是不是真缩放。
    if (P->StretchQuality > RKG_DISP_MPO_SQ_HIGH ||
        (P->StretchQuality < RKG_DISP_MPO_SQ_BILINEAR && (SrcW != DstW || SrcH != DstH))) {
      Out->SrcW = SrcW;
      Out->SrcH = SrcH;
      Out->DstW = DstW;
      Out->DstH = DstH;
      return RkgDispMpoReject(Out, i, RKG_DISP_MPO_F_STRETCH, P->StretchQuality, P);
    }
    Out->Planes++;
  }
  if (Out->Planes == 0u) {
    // 平面数非 0 但全关着：与平面数 0 同一种处理，不写窗口
    Out->Result = RKG_DISP_MPO_CHK_OFF;
    return Out->Result;
  }
  // 折算的各条都通过，但翻页不按折算后的平面写窗口：放行会让画面与系统以为的位置不同，整次拒绝。
  // 取值写合成后参数的横向倍率（1/1000），原因说明翻页一侧的限制。
  if (Post != NULL && In->PostFlip == 0u) {
    Out->Planes = 0u;
    return RkgDispMpoRejectWhy(Out, 0u, RKG_DISP_MPO_F_POST_COMP, Pj.ScaleXMilli, NULL,
                               "post composition folds into the planes, but the flip writes the planes unfolded");
  }
  Out->Result = RKG_DISP_MPO_CHK_OK;
  return Out->Result;
}

// ---- 按源分组的核对 ----------------------------------------------------------------------------------------------
// 第 3 版的平面表里每个平面自带 VidPnSourceId，一次调用可以跨源；驱动不能拿第 0 个平面的源当整次调用的源。
// 分组由 DDI 做（端口、池与模式只有它知道），这里逐组调用上面那个单源函数，唯一多做的事是把组内平面序号
// 换成整次调用里的序号：日志与 ReturnInfo.FailingPlane 都按整次调用报，系统才认得是第几个平面。
// 组内窗口、层号等判据一条不改，单源（一个组）走出来的结论与直接调用 RkgDispCalcMpoCheck3 逐项相同。
uint32_t
RkgDispCalcMpoCheck3Groups (const RKG_DISP_MPO_CHECK3_GROUPS_IN *In, RKG_DISP_MPO_CHECK3 *Out)
{
  RKG_DISP_MPO_CHECK3_IN              GIn;
  RKG_DISP_MPO_CHECK3                 GOut;
  const RKG_DISP_MPO_CHECK3_GROUP_IN *G;
  uint32_t                            Global;
  uint32_t                            R;
  uint32_t                            g;

  if (Out == NULL) {
    return RKG_DISP_MPO_CHK_REJECT;
  }
  *Out = RkgDispMpoZeroCheck;
  Out->Result = RKG_DISP_MPO_CHK_OK;
  if (In == NULL || In->Groups == NULL || In->GroupCount == 0u) {
    return RkgDispMpoReject(Out, 0u, RKG_DISP_MPO_F_PARAM, 0u, NULL);
  }
  for (g = 0u; g < In->GroupCount; g++) {
    G = &In->Groups[g];
    GIn.Source = G->Source;
    GIn.ModeWidth = G->ModeWidth;
    GIn.ModeHeight = G->ModeHeight;
    GIn.Post = G->Post;         // 调用方只把本源不恒等的一项交进组；恒等的与没给的都是空
    GIn.PostFlip = In->PostFlip;
    GIn.OutputColorSpace = G->OutputColorSpace;
    GIn.Encoding = G->Encoding;
    GIn.WireCsc = G->WireCsc;
    GIn.PlaneCount = G->PlaneCount;
    GIn.Planes = G->Planes;
    GIn.Pool = G->Pool;
    GIn.DeskGeom = G->DeskGeom;   // 层 0 的复合用本口的窗口几何记录；没有时按 1:1
    R = RkgDispCalcMpoCheck3(&GIn, &GOut);
    if (R == RKG_DISP_MPO_CHK_REJECT) {
      // 组内序号 → 整次调用里的序号；表比平面数短时按组内序号报（调用方没给表）
      Global = GOut.Plane;
      if (G->Global != NULL && Global < G->PlaneCount) {
        Global = G->Global[Global];
      }
      *Out = GOut;
      Out->Source = G->Source;
      Out->Plane = Global;
      return RKG_DISP_MPO_CHK_REJECT;
    }
    Out->Planes += GOut.Planes;
  }
  return Out->Result;
}

// 失败字段码的固定英文名（日志与诊断用）。不认识的值返回 "unknown"。
const char *
RkgDispCalcMpoFieldName (uint32_t Field)
{
  switch (Field) {
    case RKG_DISP_MPO_F_NONE:
      return "none";
    case RKG_DISP_MPO_F_PARAM:
      return "plane table";
    case RKG_DISP_MPO_F_SOURCE:
      return "VidPnSourceId";
    case RKG_DISP_MPO_F_COUNT:
      return "PlaneCount";
    case RKG_DISP_MPO_F_POST_COMP:
      return "pPostComposition";
    case RKG_DISP_MPO_F_POOL:
      return "pool plane count";
    case RKG_DISP_MPO_F_LAYER:
      return "LayerIndex";
    case RKG_DISP_MPO_F_WINDOW:
      return "window for the layer";
    case RKG_DISP_MPO_F_FORMAT:
      return "Format";
    case RKG_DISP_MPO_F_SRC_LEFT:
      return "SrcRect.left";
    case RKG_DISP_MPO_F_SRC_TOP:
      return "SrcRect.top";
    case RKG_DISP_MPO_F_SRC_RIGHT:
      return "SrcRect.right";
    case RKG_DISP_MPO_F_SRC_BOTTOM:
      return "SrcRect.bottom";
    case RKG_DISP_MPO_F_SRC_WIDTH:
      return "SrcRect.width (odd in a downscale)";
    case RKG_DISP_MPO_F_DST_RIGHT:
      return "DstRect.right";
    case RKG_DISP_MPO_F_DST_BOTTOM:
      return "DstRect.bottom";
    case RKG_DISP_MPO_F_SCALE:
      return "scale factor (1/1000)";
    case RKG_DISP_MPO_F_ROTATION:
      return "Rotation";
    case RKG_DISP_MPO_F_FLIP:
      return "Flags";
    case RKG_DISP_MPO_F_BLEND:
      return "Blend";
    case RKG_DISP_MPO_F_COLOR_SPACE:
      return "ColorSpaceType";
    case RKG_DISP_MPO_F_STRETCH:
      return "StretchQuality";
    case RKG_DISP_MPO_F_SDR_WHITE:
      return "SDRWhiteLevel";
    case RKG_DISP_MPO_F_LAYER_TWICE:
      return "LayerIndex (used by two planes)";
    case RKG_DISP_MPO_F_LAYOUT:
      return "allocation layout";
    case RKG_DISP_MPO_F_ALLOC_WIDTH:
      return "allocation width";
    case RKG_DISP_MPO_F_ALLOC_HEIGHT:
      return "allocation height";
    case RKG_DISP_MPO_F_AFBC_TOP_GT4:
      return "SrcRect.top (afbc gt4 alignment)";
    case RKG_DISP_MPO_F_AFBC_TOP_GT2:
      return "SrcRect.top (afbc gt2 alignment)";
    case RKG_DISP_MPO_F_ALLOC_SEGMENT:
      return "allocation segment";
    case RKG_DISP_MPO_F_CHROMA_OFFSET:
      return "allocation chroma offset";
    case RKG_DISP_MPO_F_OUTPUT_CS:
      return "output color space";
    default:
      return "unknown";
  }
}

// =====================================================================================================================
// 叠加窗口的写表
// =====================================================================================================================
// 12 笔的顺序与每笔的掩码见 dispout_mpo.h 的说明。要点：
//   1. 本表只写 Esmart 窗口（第二个口 CLUSTER1 桌面布局的 ESMART0、第一个口 CLUSTER2 桌面布局的 ESMART2），Cluster
//      窗口的字段与 Esmart 不同，由下面的 Cluster 写表处理；
//   2. 读通道号与 YMIRROR 在同一个寄存器（CTRL1），并成一笔写；提交前影子寄存器可能仍是旧值，单独先写会被读改写
//      盖掉 [DSP-SCAN-CURS]；
//   3. 格式与 CSC 各占 REGION0_CTRL 的 [5:1] 与 CTRL0 的 [3:2]，两项都按位写，别人的位不动；
//   4. 关窗口清 WIN_EN、UV 交换与 Y2R（同一个窗口会在相邻两帧承载 RGB 与 YUV 平面），格式位保持现值。
// 相同的原因码只写第一次、之后只计数由调用方做（与池的拒绝同一套做法）。
static const RKG_DISP_MPO_WIN_PLAN RkgDispMpoZeroWinPlan = { 0u };

// Esmart 的 RB 交换位是 REGION0_CTRL bit14，与格式码同一个寄存器 [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:353]。
// A8B8G8R8 在内存里是 R、G、B、A，窗口按 B、G、R、A 取数，因此不置这一位时红蓝互换 [DSP-PRES-BLT]。
#define RKG_DISP_MPO_WIN_RB_SWAP_MASK  0x00004000u
// CTRL0 的 yuv2rgb_en：YUV 平面在 RGB 线路上置 1（矩阵在 [3:2]），RGB 平面与关窗清 0。
#define RKG_DISP_MPO_WIN_Y2R           0x00000001u
// CTRL0 里本表管的位：Y2R（bit0，本表写 0）、R2Y（bit1）、CSC 模式（[3:2]）
// [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:363-365]。
#define RKG_DISP_MPO_WIN_CTRL0_MASK    (RKG_DISP_LAYER_CTRL0_MASK | RKG_DISP_MPO_WIN_Y2R)
// CTRL1 里本表管的位：YMIRROR（bit31）、YRGB 读通道号（[8:4]）、UV 读通道号（[16:12]）
// [EXT-VOP][DSP-SCAN-CURS]。
#define RKG_DISP_MPO_WIN_CTRL1_MASK    0x8001F1F0u
#define RKG_DISP_MPO_WIN_ID_MAX        0xEu
// 源与目标都不小于 4×4，源不超过 4096×4320 [EXT-VOP]。
#define RKG_DISP_MPO_WIN_MIN           4u
#define RKG_DISP_MPO_WIN_MAX_W         4096u
#define RKG_DISP_MPO_WIN_MAX_H         4320u
// SCL_CTRL 的两个模式位在 [1:0]（X）与 [5:4]（Y），两个滤波位在 [3:2]（X）与 [7:6]（Y），1 = 双线性、2 = 双三次（放大）
// 或平均（缩小）[EXT-VOP]；每个轴的 4 位值 = 模式 | 滤波 << 2，由 RkgDispCalcMpoSclFilter 按轴算。1:1 时两个轴都是
// 模式 0 与滤波 1，整字 0x44（开发板实测：EDK2 写的也是这个值）。
// 模式取值用 dispout_regs.h 的 RKG_DISP_SCALE_MODE_*，与克隆模式的缩放取值同源。

// 本表只接 Esmart 窗口（第二个口 ESMART0/1，第一个口 ESMART2/3）。
static uint32_t
RkgDispMpoWinIsEsmart (uint32_t Window)
{
  return (Window == RKG_DISP_WIN_ESMART0 || Window == RKG_DISP_WIN_ESMART1 || Window == RKG_DISP_WIN_ESMART2 ||
          Window == RKG_DISP_WIN_ESMART3)
             ? 1u
             : 0u;
}

// 分配格式 → VOP2 的窗口格式码与 RB 交换。21、22（A8R8G8B8、X8R8G8B8）在内存里是 B、G、R、A，格式码 ARGB8888 = 0
// 直接取数；32（A8B8G8R8）是 R、G、B、A，同一个格式码再加 RB 交换位。别的格式返回 0（要经 blit 换格式）
// [DSP-PRES-BLT]。格式码见 dispout_regs.h 的 RKG_DISP_LAYER_FMT_ARGB8888。
static uint32_t
RkgDispMpoWinFormat (uint32_t Format, uint32_t *Code, uint32_t *RbSwap)
{
  *Code = RKG_DISP_LAYER_FMT_ARGB8888;
  *RbSwap = 0u;
  if (Format == RKG_DISP_FMT_A8R8G8B8 || Format == RKG_DISP_FMT_X8R8G8B8) {
    return 1u;
  }
  if (Format == RKG_DISP_MPO_FMT_A8B8G8R8) {
    *RbSwap = 1u;
    return 1u;
  }
  return 0u;
}

// 一个轴的裁剪：目标 [Dst0, Dst1) 裁到 [0, Screen)，源按同一比例前移并缩短。
// SrcOff 是在源里被裁掉的像素数（按倍率换算，向下取整）；SrcLen 是裁剪后要扫的源长（至少 1 像素）。
// 返回 1 = 还有一部分在屏内；返回 0 = 整块在屏外或参数不合格。全部用 64 位算，免得 4 倍放大时越界。
static uint32_t
RkgDispMpoWinClipAxis (int32_t Dst0, int32_t Dst1, int32_t Src0, int32_t Src1, uint32_t Screen, uint32_t *Dst,
                       uint32_t *DstLen, uint32_t *SrcOff, uint32_t *SrcLen)
{
  int64_t Span;
  int64_t SrcSpan;
  int64_t Lo;
  int64_t Hi;
  int64_t Skip;
  int64_t Len;

  if (Dst1 <= Dst0 || Src1 <= Src0 || Screen == 0u) {
    return 0u;
  }
  Span = (int64_t)Dst1 - (int64_t)Dst0;
  SrcSpan = (int64_t)Src1 - (int64_t)Src0;
  Lo = ((int64_t)Dst0 > 0) ? (int64_t)Dst0 : 0;
  Hi = ((int64_t)Dst1 < (int64_t)Screen) ? (int64_t)Dst1 : (int64_t)Screen;
  if (Hi <= Lo) {
    return 0u;
  }
  Skip = Lo - (int64_t)Dst0;                        // 左边（上边）被裁掉的目标像素
  *Dst = (uint32_t)Lo;
  *DstLen = (uint32_t)(Hi - Lo);
  *SrcOff = (uint32_t)((Skip * SrcSpan) / Span);    // 1:1 时正好等于 Skip
  Len = ((Hi - Lo) * SrcSpan) / Span;
  if (Len < 1) {
    Len = 1;
  }
  if (Len > SrcSpan - (int64_t)*SrcOff) {
    Len = SrcSpan - (int64_t)*SrcOff;               // 向下取整后再夹住，别越过源矩形的右边（下边）
  }
  *SrcLen = (uint32_t)((Len < 1) ? 1 : Len);
  return 1u;
}

// 一个轴的缩放：返回 12 位小数的因子（1.0 = 0x1000，1:1 写 0）与 SCL_CTRL 的模式位。倍率超出 1/8～8 时返回 0。
// 因子按"源 ÷ 目标"算，1:1 由硬件按不缩放处理（依据主线 rockchip_drm_vop2.c 的 vop2_setup_scale，推断）。
static uint32_t
RkgDispMpoWinScaleAxis (uint32_t Src, uint32_t Dst, uint32_t *Factor, uint32_t *Mode)
{
  if (Src == 0u || Dst == 0u) {
    return 0u;
  }
  if ((uint64_t)Src > (uint64_t)Dst * 8u || (uint64_t)Dst > (uint64_t)Src * 8u) {
    return 0u;
  }
  // 因子照 vop2_scale_factor 的算式（RkgDispCalcScaleFactor，定义在 dispout_calc.c）：
  // 放大 ((源 − 1) << 16) / (目标 − 1)，双线性缩小 ((源 − 1) << 12) / (目标 − 1)，初值逐次减 1 校准，1:1 写 0。
  *Mode = (Src == Dst) ? RKG_DISP_SCALE_MODE_NONE
                       : ((Src < Dst) ? RKG_DISP_SCALE_MODE_UP : RKG_DISP_SCALE_MODE_DOWN);
  *Factor = RkgDispCalcScaleFactor(*Mode, Src, Dst);
  return 1u;
}

// 一个轴的滤波：判定次序见 dispout_mpo.h 的说明。缩小时滤波 2 在硬件上是"平均"而不是双三次，因此只在放大时才取
// 2（第 1 步先挡掉缩小与 1:1）。两份参考实现在 RK3588 上所有窗口的横向放大都用双三次、竖向放大都用双线性
// [参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:6035（rk3588_vop_win_data 的 hsu_filter_mode、
// vsu_filter_mode）、ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:552-648（vop2_setup_scale）]。
uint32_t
RkgDispCalcMpoSclFilter (uint32_t Mode, uint32_t Horizontal, uint32_t StretchQuality)
{
  if (Mode != RKG_DISP_SCALE_MODE_UP) {
    return 1u;
  }
  if (Horizontal == 0u) {
    return 1u;
  }
  return (StretchQuality == RKG_DISP_MPO_SQ_HIGH) ? 2u : 1u;
}

// 翻页给的拉伸质量换成写表用的值：1 照用，其余（2、没有定义的 0 与 3 起）按 2。理由见 dispout_mpo.h 的说明：
// 系统核对时对同一平面给 2、翻页时给 0，按 0 写表会把核对试算的双三次写成双线性。
uint32_t
RkgDispCalcMpoFlipQuality (uint32_t SysQuality)
{
  return (SysQuality == RKG_DISP_MPO_SQ_BILINEAR) ? RKG_DISP_MPO_SQ_BILINEAR : RKG_DISP_MPO_SQ_HIGH;
}

// 拒绝：清空输出并回原因码。Out 已经清零时只记原因。
static uint32_t
RkgDispMpoWinReject (RKG_DISP_MPO_WIN_PLAN *Out, uint32_t Reason)
{
  *Out = RkgDispMpoZeroWinPlan;
  Out->Result = Reason;
  return Reason;
}

// ---- YUV 平面的格式表、矩阵选择与整块长度 ----------------------------------------------------------------------------
// 两行格式表：NV12 与 YUY2。NV16（0x05、2、1）与 NV24（0x06、1、1）硬件能扫，Windows 没有对应的分配格式，核对收不到；
// 写表按描述工作，单测用手写的两行核对表的通用性。
static const RKG_DISP_MPO_YUV_FMT RkgDispMpoYuvFmt[] = {
    { RKG_DISP_MPO_FMT_NV12, 0x04u, 2u, 2u, 2u, 1u, 1u, "NV12", NULL },
    { RKG_DISP_MPO_FMT_YUY2, 0x0Au, 2u, 1u, 1u, 2u, 1u, "YUY2", NULL },
};

// P010 的样点是 16 位容器；Esmart 只读 8 位与瑞芯微紧凑的 10 位（4 个样点 5 字节），读不了 16 位容器
// [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:15142-15147]。
static const char RkgDispMpoP010Why[] =
    "p010 has 16-bit samples; the esmart window reads 8-bit or packed 10-bit yuv only";

uint32_t
RkgDispCalcMpoYuvFormat (uint32_t Format, RKG_DISP_MPO_YUV_FMT *Out)
{
  static const RKG_DISP_MPO_YUV_FMT Zero = { 0u };
  uint32_t I;

  if (Out == NULL) {
    return 0u;
  }
  *Out = Zero;
  for (I = 0u; I < (uint32_t)(sizeof(RkgDispMpoYuvFmt) / sizeof(RkgDispMpoYuvFmt[0])); I++) {
    if (RkgDispMpoYuvFmt[I].Format == Format) {
      *Out = RkgDispMpoYuvFmt[I];
      return 1u;
    }
  }
  if (Format == RKG_DISP_MPO_FMT_P010) {
    Out->Why = RkgDispMpoP010Why;
  }
  return 0u;
}

// 平面颜色空间是不是 YCbCr 类。D3DDDI_COLOR_SPACE_TYPE 的 0～24 逐个按 SDK 的名字分类
// [SDK: shared/d3dukmdt.h 的 D3DDDI_COLOR_SPACE_TYPE]：5～11、13、15、16、18、19、22～24 是 YCbCr，其余是 RGB 或保留。
static uint32_t
RkgDispMpoYuvIsYcbcr (uint32_t Cs)
{
  switch (Cs) {
    case 5u:
    case 6u:
    case 7u:
    case 8u:
    case 9u:
    case 10u:
    case 11u:
    case 13u:
    case 15u:
    case 16u:
    case 18u:
    case 19u:
    case 22u:
    case 23u:
    case 24u:
      return 1u;
    default:
      return 0u;
  }
}

uint32_t
RkgDispCalcMpoYuvCsc (const RKG_DISP_MPO_YUV_CSC_IN *In, RKG_DISP_MPO_YUV_CSC *Out)
{
  static const RKG_DISP_MPO_YUV_CSC Zero = { 0u };
  uint32_t                            Cs;
  uint32_t                            Matrix;

  if (Out == NULL) {
    return RKG_DISP_MPO_YUV_REJ;
  }
  *Out = Zero;
  Out->Result = RKG_DISP_MPO_YUV_REJ;
  if (In == NULL) {
    return RKG_DISP_MPO_YUV_REJ;
  }
  Cs = In->ColorSpace;
  // 1. 平面的颜色空间必须是 YCbCr 类：RGB 的平面走本表的 RGB 一支，保留值与自定义值没有矩阵
  if (RkgDispMpoYuvIsYcbcr(Cs) == 0u) {
    Out->Why = "a yuv plane needs a ycbcr color space";
    Out->WhyCode = RKG_DISP_MPO_YUV_WHY_PLANE;
    return Out->Result;
  }
  // 2. 传递函数与矩阵：HLG 窗口不转，G24 与输出的传递函数不同
  if (Cs == 18u || Cs == 19u) {
    Out->Why = "hlg has no conversion in the esmart window";
    Out->WhyCode = RKG_DISP_MPO_YUV_WHY_PLANE;
    return Out->Result;
  }
  if (Cs >= 22u && Cs <= 24u) {
    Out->Why = "a gamma 2.4 plane differs from the output transfer function";
    Out->WhyCode = RKG_DISP_MPO_YUV_WHY_PLANE;
    return Out->Result;
  }
  // 3. 按本源的输出色彩空间收（第 4 步的矩阵在同一支里定下）：SDR 收窄色域、限幅或全幅 BT.601 与限幅 BT.709；
  //    HDR10 只收 ST 2084 的 BT.2020
  if (In->OutputColorSpace == RKG_DISP_SET_TIMING_CS_G22_P709) {
    switch (Cs) {
      case 5u:
      case 7u:
        Matrix = RKG_DISP_CSC_BT601F;
        break;
      case 6u:
        Matrix = RKG_DISP_CSC_BT601L;
        break;
      case 8u:
        Matrix = RKG_DISP_CSC_BT709L;
        break;
      case 9u:
        Out->Why = "full-range bt.709 has no esmart matrix";
        Out->WhyCode = RKG_DISP_MPO_YUV_WHY_PLANE;
        return Out->Result;
      case 10u:
      case 11u:
      case 15u:
        Out->Why = "bt.2020 primaries need a gamut conversion";
        Out->WhyCode = RKG_DISP_MPO_YUV_WHY_PLANE;
        return Out->Result;
      default:                                   // 13、16：ST 2084 的平面要 HDR 输出
        Out->Why = "an st 2084 plane needs an hdr output";
        Out->WhyCode = RKG_DISP_MPO_YUV_WHY_PLANE;
        return Out->Result;
    }
  } else if (In->OutputColorSpace == RKG_DISP_SET_TIMING_CS_G2084_P2020) {
    if (Cs == 13u || Cs == 16u) {
      Matrix = RKG_DISP_CSC_BT2020;
    } else {
      Out->Why = "an sdr plane on an hdr output needs tone mapping";
      Out->WhyCode = RKG_DISP_MPO_YUV_WHY_PLANE;
      return Out->Result;
    }
  } else {
    // 输出既不是 SDR 也不是 HDR10：本驱动不给这种输出装 YUV 平面。原因串不带数字，取值由调用方写进日志
    // （核对按 WhyCode 选字段码 output color space 与取值 OutputColorSpace）。
    Out->Why = "output color space takes no yuv plane";
    Out->WhyCode = RKG_DISP_MPO_YUV_WHY_OUTPUT;
    return Out->Result;
  }
  // 5. 线路 RGB：窗口做 YUV → RGB，矩阵取上一步；线路是 YCbCr：矩阵相同才直通，否则一个窗口不能在两个矩阵之间换算
  if (In->Encoding == RKG_DISP_MPO_WIRE_RGB) {
    Out->Y2r = 1u;
    Out->Csc = Matrix;
  } else if (Matrix != In->WireCsc) {
    Out->Why = "the plane matrix differs from the ycbcr wire matrix";
    Out->WhyCode = RKG_DISP_MPO_YUV_WHY_PLANE;
    return Out->Result;
  }
  Out->Result = RKG_DISP_MPO_YUV_OK;
  return Out->Result;
}

// 整块长度里的超块边长，与 dispout_calc.h 的 RKG_DISP_AFBC_BLOCK 同值（16 像素）。
#define RKG_DISP_MPO_SPAN_AFBC_BLOCK 16u
#define RKG_DISP_MPO_SPAN_AFBC_PITCH 64u

uint32_t
RkgDispCalcMpoPlaneSpan (uint32_t Format, uint32_t Layout, uint32_t Pitch, uint32_t Height, uint64_t ChromaOffset,
                         uint64_t *Len)
{
  RKG_DISP_MPO_YUV_FMT Yuv;
  uint64_t             Total;
  uint64_t             UvPitch;

  if (Len != NULL) {
    *Len = 0u;
  }
  if (Len == NULL || Pitch == 0u || Height == 0u) {
    return 0u;
  }
  if (Layout == RKG_DISP_MPO_LAYOUT_AFBC) {
    // AFBC 的行距是超块列数 × 64（RkgDispCalcAfbcPitch），由它取回超块列数，算式交给同一份 RkgDispCalcAfbcTotal。
    if ((Pitch % RKG_DISP_MPO_SPAN_AFBC_PITCH) != 0u) {
      return 0u;
    }
    Total = RkgDispCalcAfbcTotal((Pitch / RKG_DISP_MPO_SPAN_AFBC_PITCH) * RKG_DISP_MPO_SPAN_AFBC_BLOCK, Height);
    if (Total == 0u) {
      return 0u;
    }
    *Len = Total;
    return 1u;
  }
  if (RkgDispCalcMpoYuvFormat(Format, &Yuv) != 0u) {
    if (Yuv.Planes == 2u) {
      if (ChromaOffset == 0u) {
        return 0u;
      }
      UvPitch = (uint64_t)Pitch * 2u / Yuv.HSub;
      *Len = ChromaOffset + UvPitch * (((uint64_t)Height + Yuv.VSub - 1u) / Yuv.VSub);
    } else {
      *Len = (uint64_t)Pitch * Height;
    }
    return 1u;
  }
  // 线性 RGB：整面按行距 × 高（与 RkgDispCalcFlipSpan 的 (高 − 1) × 行距 + 宽 × 4 口径不同，本函数只给整份分配算长度）
  if (Format == RKG_DISP_FMT_A8R8G8B8 || Format == RKG_DISP_FMT_X8R8G8B8 || Format == RKG_DISP_MPO_FMT_A8B8G8R8) {
    *Len = (uint64_t)Pitch * Height;
    return 1u;
  }
  return 0u;
}

// YUV 平面的 14 笔写表：裁剪与倍率沿用 RGB 一支的同一组函数，裁剪之后按色度抽样把源起点向上取整（厂商内核
// vop2_linear_yuv_format_check 的做法），色度地址与色度一组缩放照主线 vop2_setup_scale 与
// vop2_plane_atomic_update [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:7042-7130、:7865-7890]
// [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:617-646、:1308-1320]。
// REGION0_CTRL 的格式一笔带上 UV 交换与两个色度隔行位（都写 0）；SCL_CTRL 的掩码盖到 [19:0]，色度一组与亮度一组
// 一起写，两组双三次系数写 0 [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:15051-15104、:15249-15431]。
// 同一个窗口在相邻两帧可能承载 RGB 与 YUV 平面（第一个口的两层会在 Esmart 与 Cluster 之间换窗口），所以 RGB 一支
// 也用这两个掩码、色度一组与系数写 0：换回 RGB 时不会留下 YUV 专用的位（格式码由这一笔自己写全）。
#define RKG_DISP_MPO_WIN_ESMART_FMT_MASK                                                                               \
  (RKG_DISP_LAYER_FMT_MASK | RKG_DISP_LAYER_UV_SWAP | RKG_DISP_LAYER_CBCR_GT2 | RKG_DISP_LAYER_CBCR_GT4 |              \
   RKG_DISP_MPO_WIN_RB_SWAP_MASK)
// SCL_CTRL 的掩码盖到 [19:0]：亮度与色度两组各两个模式位、两个滤波位，再加两组双三次系数 [19:16]。两组系数写 0
// （PRECISE），横向放大用双三次时按它插值 [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:15257-15275]；厂商内核
// 每次也写 `bic_coe_sel = 0` [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:3759]。
#define RKG_DISP_MPO_WIN_ESMART_SCL_MASK 0x000FFFFFu

uint32_t
RkgDispCalcMpoYuvWrites (const RKG_DISP_MPO_WIN_IN *In, const RKG_DISP_MPO_YUV_FMT *Yuv, RKG_DISP_MPO_WIN_PLAN *Out)
{
  RKG_DISP_LAYER_WIN      Win;
  RKG_DISP_MPO_WIN_PLAN   P;
  uint32_t                Sx;
  uint32_t                Sy;
  uint32_t                Sw;
  uint32_t                Sh;
  uint32_t                Dx;
  uint32_t                Dy;
  uint32_t                Dw;
  uint32_t                Dh;
  uint32_t                Fx;
  uint32_t                Fy;
  uint32_t                Mx;
  uint32_t                My;
  uint32_t                Cfx;
  uint32_t                Cfy;
  uint32_t                Cmx;
  uint32_t                Cmy;
  uint32_t                X;
  uint32_t                Top;
  uint32_t                First;
  uint32_t                Csw;
  uint32_t                Csh;
  uint32_t                Crows;
  uint32_t                Cfirst;
  uint32_t                Csc;
  uint64_t                Mst;
  uint64_t                UvPitch;
  uint64_t                CbcrMst;
  uint64_t                Last;
  uint32_t                Base;

  if (Out == NULL) {
    return RKG_DISP_MPO_WIN_REJ_PARAM;
  }
  *Out = RkgDispMpoZeroWinPlan;
  if (In == NULL || Yuv == NULL) {
    return RkgDispMpoWinReject(Out, RKG_DISP_MPO_WIN_REJ_PARAM);
  }
  if (RkgDispMpoWinIsEsmart(In->Window) == 0u || RkgDispCalcLayerWindow(In->Window, &Win) == 0u) {
    return RkgDispMpoWinReject(Out, RKG_DISP_MPO_WIN_REJ_WINDOW);
  }
  // 源矩形：左上非负、宽高为正（与 RGB 一支同一组判据、同一个次序）
  if (In->SrcLeft < 0 || In->SrcTop < 0 || In->SrcRight <= In->SrcLeft || In->SrcBottom <= In->SrcTop ||
      In->ScreenW == 0u || In->ScreenH == 0u) {
    return RkgDispMpoWinReject(Out, RKG_DISP_MPO_WIN_REJ_RECT);
  }
  if ((uint32_t)(In->SrcRight - In->SrcLeft) > RKG_DISP_MPO_WIN_MAX_W ||
      (uint32_t)(In->SrcBottom - In->SrcTop) > RKG_DISP_MPO_WIN_MAX_H) {
    return RkgDispMpoWinReject(Out, RKG_DISP_MPO_WIN_REJ_RECT);
  }
  if (In->BufW == 0u || In->BufH == 0u || (uint32_t)In->SrcRight > In->BufW || (uint32_t)In->SrcBottom > In->BufH) {
    return RkgDispMpoWinReject(Out, RKG_DISP_MPO_WIN_REJ_ALLOC);
  }
  if (In->YrgbId == 0u || In->YrgbId > RKG_DISP_MPO_WIN_ID_MAX || In->UvId == 0u ||
      In->UvId > RKG_DISP_MPO_WIN_ID_MAX || In->YrgbId == In->UvId) {
    return RkgDispMpoWinReject(Out, RKG_DISP_MPO_WIN_REJ_IDS);
  }
  // 行距：非 0、4 的倍数，装得下从分配左边到源矩形右边的一行；每像素字节按亮度平面取。
  // VIR 的两个 16 位字段各装一个行距 ÷ 4，亮度与色度两条都要装得下
  if (In->Pitch == 0u || (In->Pitch & 3u) != 0u ||
      (uint64_t)In->Pitch < (uint64_t)(uint32_t)In->SrcRight * Yuv->LumaBytes || In->Pitch > 0xFFFFu * 4u ||
      ((uint64_t)In->Pitch * 2u / Yuv->HSub) > 0xFFFFu * 4u) {
    return RkgDispMpoWinReject(Out, RKG_DISP_MPO_WIN_REJ_PITCH);
  }
  if (In->Pa == 0u || (In->Pa & RKG_DISP_PA_PAGE_MASK) != 0u || In->Pa >= RKG_DISP_PA_MAX) {
    return RkgDispMpoWinReject(Out, RKG_DISP_MPO_WIN_REJ_PA);
  }
  // 半平面格式没有色度起点就没法算色度地址
  if (Yuv->Planes == 2u && In->ChromaOffset == 0u) {
    return RkgDispMpoWinReject(Out, RKG_DISP_MPO_WIN_REJ_PARAM);
  }

  // ---- 裁剪、取整、缩放 ----
  if (RkgDispMpoWinClipAxis(In->DstLeft, In->DstRight, In->SrcLeft, In->SrcRight, In->ScreenW, &Dx, &Dw, &Sx, &Sw) ==
          0u ||
      RkgDispMpoWinClipAxis(In->DstTop, In->DstBottom, In->SrcTop, In->SrcBottom, In->ScreenH, &Dy, &Dh, &Sy, &Sh) ==
          0u) {
    return RkgDispMpoWinReject(Out, RKG_DISP_MPO_WIN_REJ_OUT);
  }
  X = (uint32_t)In->SrcLeft + Sx;
  Top = (In->FlipVertical != 0u) ? ((uint32_t)In->SrcBottom - Sy - Sh) : ((uint32_t)In->SrcTop + Sy);
  // 色度抽样：源起点向上取到 vsub 的倍数，源宽高随之减 1；垂直翻转时源高再取到 (起点 + 高) 为偶数
  if (Yuv->HSub == 2u && (X & 1u) != 0u) {
    X++;
    Sw--;
  }
  if (Yuv->VSub == 2u && (Top & 1u) != 0u) {
    Top++;
    Sh--;
  }
  if (Yuv->VSub == 2u && In->FlipVertical != 0u && ((Top + Sh) & 1u) != 0u) {
    Sh--;
  }
  if (Sw < RKG_DISP_MPO_WIN_MIN || Sh < RKG_DISP_MPO_WIN_MIN || Dw < RKG_DISP_MPO_WIN_MIN ||
      Dh < RKG_DISP_MPO_WIN_MIN) {
    return RkgDispMpoWinReject(Out, RKG_DISP_MPO_WIN_REJ_MIN);
  }
  if (Sw > Dw && (Sw & 1u) != 0u) {
    return RkgDispMpoWinReject(Out, RKG_DISP_MPO_WIN_REJ_ODD);
  }
  if (RkgDispMpoWinScaleAxis(Sw, Dw, &Fx, &Mx) == 0u || RkgDispMpoWinScaleAxis(Sh, Dh, &Fy, &My) == 0u) {
    return RkgDispMpoWinReject(Out, RKG_DISP_MPO_WIN_REJ_SCALE);
  }
  // 色度一组：源宽高各除以抽样倍数，目标不变，滤波按同一规则（主线 vop2_setup_scale 的 cbcr 一支）
  Csw = Sw / Yuv->HSub;
  Csh = Sh / Yuv->VSub;
  if (RkgDispMpoWinScaleAxis(Csw, Dw, &Cfx, &Cmx) == 0u || RkgDispMpoWinScaleAxis(Csh, Dh, &Cfy, &Cmy) == 0u) {
    return RkgDispMpoWinReject(Out, RKG_DISP_MPO_WIN_REJ_SCALE);
  }

  // ---- 地址 ----
  First = (In->FlipVertical != 0u) ? (Top + Sh - 1u) : Top;
  Mst = In->Pa + (uint64_t)First * In->Pitch + (uint64_t)X * Yuv->LumaBytes;
  Last = In->Pa + (uint64_t)(Top + Sh - 1u) * In->Pitch + (uint64_t)(X + Sw) * Yuv->LumaBytes;
  if (Mst >= RKG_DISP_PA_MAX || Last > RKG_DISP_PA_MAX) {
    return RkgDispMpoWinReject(Out, RKG_DISP_MPO_WIN_REJ_PA);
  }
  UvPitch = 0u;
  CbcrMst = In->Pa;
  if (Yuv->Planes == 2u) {
    // 色度行距 = 亮度行距 × 2 ÷ hsub；首行的算式照厂商内核：不翻转取起点 y ÷ vsub，翻转取 (起点 y + 源高) ÷ vsub − 1
    UvPitch = (uint64_t)In->Pitch * 2u / Yuv->HSub;
    Crows = (Sh + Yuv->VSub - 1u) / Yuv->VSub;
    Cfirst = (In->FlipVertical != 0u) ? ((Top + Sh) / Yuv->VSub - 1u) : (Top / Yuv->VSub);
    CbcrMst = In->Pa + In->ChromaOffset + (uint64_t)Cfirst * UvPitch + (uint64_t)(X / Yuv->HSub) * 2u;
    // 最后一个字节按色度平面算：不翻转是最末一行，翻转是首行（向上取，地址最高的那一行）
    Last = In->Pa + In->ChromaOffset +
           (uint64_t)((In->FlipVertical != 0u) ? Cfirst : (Cfirst + Crows - 1u)) * UvPitch +
           (uint64_t)(X / Yuv->HSub) * 2u + (uint64_t)(Sw / Yuv->HSub) * 2u;
    if (CbcrMst >= RKG_DISP_PA_MAX || Last > RKG_DISP_PA_MAX) {
      return RkgDispMpoWinReject(Out, RKG_DISP_MPO_WIN_REJ_PA);
    }
  }

  // ---- 填表 ----
  Base = Win.Offset;
  Csc = (In->Y2r != 0u) ? (RKG_DISP_MPO_WIN_Y2R | ((In->YuvCsc << RKG_DISP_WIN_CTRL0_CSC_SHIFT) & RKG_DISP_WIN_CTRL0_CSC_MASK)) : 0u;
  P.Result = RKG_DISP_MPO_WIN_OK;
  P.SrcX = X;
  P.SrcY = Top;
  P.SrcW = Sw;
  P.SrcH = Sh;
  P.DstX = Dx;
  P.DstY = Dy;
  P.DstW = Dw;
  P.DstH = Dh;
  P.Mst = (uint32_t)Mst;
  P.ActInfo = ((Sh - 1u) << 16) | (Sw - 1u);
  P.DspInfo = ((Dh - 1u) << 16) | (Dw - 1u);
  P.DspSt = (Dy << 16) | Dx;
  P.SclFactor = (Fy << 16) | Fx;
  // 亮度与色度各两轴的模式与滤波：每个轴的 4 位值 = 模式 | 滤波 << 2，两轴的滤波按同一规则（RkgDispCalcMpoSclFilter）
  P.SclCtrl = (Mx | (RkgDispCalcMpoSclFilter(Mx, 1u, In->StretchQuality) << 2u)) |
              ((My | (RkgDispCalcMpoSclFilter(My, 0u, In->StretchQuality) << 2u)) << 4u) |
              ((Cmx | (RkgDispCalcMpoSclFilter(Cmx, 1u, In->StretchQuality) << 2u)) << 8u) |
              ((Cmy | (RkgDispCalcMpoSclFilter(Cmy, 0u, In->StretchQuality) << 2u)) << 12u);
  P.FormatCode = Yuv->Code;
  P.RbSwap = 0u;
  P.Writes = RKG_DISP_MPO_WIN_YUV_WRITES;

  P.W[0].Off = Base + RKG_DISP_WIN_SCL_FACTOR_OFF;
  P.W[0].Mask = RKG_DISP_LAYER_ANY;
  P.W[0].Val = P.SclFactor;
  P.W[1].Off = Base + RKG_DISP_WIN_SCL_FACTOR_CBCR_OFF;
  P.W[1].Mask = RKG_DISP_LAYER_ANY;
  P.W[1].Val = (Cfy << 16) | Cfx;
  P.W[2].Off = Base + RKG_DISP_WIN_SCL_CTRL_OFF;
  P.W[2].Mask = RKG_DISP_MPO_WIN_ESMART_SCL_MASK;
  P.W[2].Val = P.SclCtrl;
  P.W[3].Off = Base + RKG_DISP_WIN_CTRL1_OFF;
  P.W[3].Mask = RKG_DISP_MPO_WIN_CTRL1_MASK;
  P.W[3].Val = ((In->FlipVertical != 0u) ? 0x80000000u : 0u) | (In->UvId << 12) | (In->YrgbId << 4);
  P.W[4].Off = Base + RKG_DISP_WIN_REGION0_CTRL_OFF;
  P.W[4].Mask = RKG_DISP_MPO_WIN_ESMART_FMT_MASK;
  P.W[4].Val = (Yuv->Code << 1u) | ((Yuv->UvSwap != 0u) ? RKG_DISP_LAYER_UV_SWAP : 0u);
  P.W[5].Off = Base + RKG_DISP_WIN_VIR_OFF;
  P.W[5].Mask = RKG_DISP_LAYER_ANY;
  P.W[5].Val = (In->Pitch / 4u) | ((uint32_t)(UvPitch / 4u) << 16);
  P.W[6].Off = Base + RKG_DISP_WIN_YRGB_MST_OFF;
  P.W[6].Mask = RKG_DISP_LAYER_ANY;
  P.W[6].Val = P.Mst;
  P.W[7].Off = Base + RKG_DISP_WIN_MST_CBCR_OFF;
  P.W[7].Mask = RKG_DISP_LAYER_ANY;
  P.W[7].Val = (uint32_t)CbcrMst;
  P.W[8].Off = Base + RKG_DISP_WIN_ACT_INFO_OFF;
  P.W[8].Mask = RKG_DISP_LAYER_ANY;
  P.W[8].Val = P.ActInfo;
  P.W[9].Off = Base + RKG_DISP_WIN_DSP_INFO_OFF;
  P.W[9].Mask = RKG_DISP_LAYER_ANY;
  P.W[9].Val = P.DspInfo;
  P.W[10].Off = Base + RKG_DISP_WIN_DSP_ST_OFF;
  P.W[10].Mask = RKG_DISP_LAYER_ANY;
  P.W[10].Val = P.DspSt;
  P.W[11].Off = Base + RKG_DISP_WIN_REGION0_CTRL_OFF;
  P.W[11].Mask = RKG_DISP_LAYER_WIN_EN;
  P.W[11].Val = RKG_DISP_LAYER_WIN_EN;
  P.W[12].Off = Base + RKG_DISP_WIN_CTRL0_OFF;
  P.W[12].Mask = RKG_DISP_MPO_WIN_CTRL0_MASK;
  P.W[12].Val = Csc;
  P.W[13].Off = Base + RKG_DISP_WIN_AXI_CTRL_OFF;
  P.W[13].Mask = RKG_DISP_MPO_AXI_BUS_MASK;
  P.W[13].Val = (In->Bus & 1u) << 1u;

  *Out = P;
  return P.Result;
}

uint32_t
RkgDispCalcMpoWindowWrites (const RKG_DISP_MPO_WIN_IN *In, RKG_DISP_MPO_WIN_PLAN *Out)
{
  RKG_DISP_MPO_YUV_FMT Yuv;
  RKG_DISP_LAYER_WIN  Win;
  RKG_DISP_MPO_WIN_PLAN P;
  uint32_t            Sx;
  uint32_t            Sy;
  uint32_t            Sw;
  uint32_t            Sh;
  uint32_t            Dx;
  uint32_t            Dy;
  uint32_t            Dw;
  uint32_t            Dh;
  uint32_t            Code;
  uint32_t            RbSwap;
  uint32_t            Fx;
  uint32_t            Fy;
  uint32_t            Mx;
  uint32_t            My;
  uint32_t            X;
  uint32_t            Top;
  uint32_t            First;
  uint64_t            Mst;
  uint32_t            Base;

  if (Out == NULL) {
    return RKG_DISP_MPO_WIN_REJ_PARAM;
  }
  *Out = RkgDispMpoZeroWinPlan;
  if (In == NULL) {
    return RkgDispMpoWinReject(Out, RKG_DISP_MPO_WIN_REJ_PARAM);
  }
  // 先判窗口，再按格式分两支：YUV（NV12、YUY2）走 14 笔，其余走下面的 12 笔
  if (RkgDispMpoWinIsEsmart(In->Window) == 0u || RkgDispCalcLayerWindow(In->Window, &Win) == 0u) {
    return RkgDispMpoWinReject(Out, RKG_DISP_MPO_WIN_REJ_WINDOW);
  }
  if (RkgDispCalcMpoYuvFormat(In->Format, &Yuv) != 0u) {
    return RkgDispCalcMpoYuvWrites(In, &Yuv, Out);
  }
  if (RkgDispMpoWinFormat(In->Format, &Code, &RbSwap) == 0u) {
    return RkgDispMpoWinReject(Out, RKG_DISP_MPO_WIN_REJ_FORMAT);
  }
  // 源矩形：左上非负、宽高为正
  if (In->SrcLeft < 0 || In->SrcTop < 0 || In->SrcRight <= In->SrcLeft || In->SrcBottom <= In->SrcTop ||
      In->ScreenW == 0u || In->ScreenH == 0u) {
    return RkgDispMpoWinReject(Out, RKG_DISP_MPO_WIN_REJ_RECT);
  }
  if ((uint32_t)(In->SrcRight - In->SrcLeft) > RKG_DISP_MPO_WIN_MAX_W ||
      (uint32_t)(In->SrcBottom - In->SrcTop) > RKG_DISP_MPO_WIN_MAX_H) {
    return RkgDispMpoWinReject(Out, RKG_DISP_MPO_WIN_REJ_RECT);
  }
  // 源矩形在分配之内：地址从分配首地址按源矩形算，越出分配就读到别的内存
  if (In->BufW == 0u || In->BufH == 0u || (uint32_t)In->SrcRight > In->BufW || (uint32_t)In->SrcBottom > In->BufH) {
    return RkgDispMpoWinReject(Out, RKG_DISP_MPO_WIN_REJ_ALLOC);
  }
  // 读通道号：有效值 0x1～0xE，同一个窗口的两个号不能相同（同一条总线上每个窗口要两个互不相同的号）
  if (In->YrgbId == 0u || In->YrgbId > RKG_DISP_MPO_WIN_ID_MAX || In->UvId == 0u ||
      In->UvId > RKG_DISP_MPO_WIN_ID_MAX || In->YrgbId == In->UvId) {
    return RkgDispMpoWinReject(Out, RKG_DISP_MPO_WIN_REJ_IDS);
  }
  // 行距：非 0、4 的倍数（VIR 的单位是 32 位字），装得下从分配左边到源矩形右边的一行
  if (In->Pitch == 0u || (In->Pitch & 3u) != 0u || (uint64_t)In->Pitch < (uint64_t)(uint32_t)In->SrcRight * 4u) {
    return RkgDispMpoWinReject(Out, RKG_DISP_MPO_WIN_REJ_PITCH);
  }
  // 地址：非 0、页对齐（与换基址同一套约束）
  if (In->Pa == 0u || (In->Pa & RKG_DISP_PA_PAGE_MASK) != 0u || In->Pa >= RKG_DISP_PA_MAX) {
    return RkgDispMpoWinReject(Out, RKG_DISP_MPO_WIN_REJ_PA);
  }

  // ---- 裁剪：先左右、再上下，两轴各自按倍率换算源 ----
  if (RkgDispMpoWinClipAxis(In->DstLeft, In->DstRight, In->SrcLeft, In->SrcRight, In->ScreenW, &Dx, &Dw, &Sx, &Sw) ==
          0u ||
      RkgDispMpoWinClipAxis(In->DstTop, In->DstBottom, In->SrcTop, In->SrcBottom, In->ScreenH, &Dy, &Dh, &Sy, &Sh) ==
          0u) {
    return RkgDispMpoWinReject(Out, RKG_DISP_MPO_WIN_REJ_OUT);
  }
  if (Sw < RKG_DISP_MPO_WIN_MIN || Sh < RKG_DISP_MPO_WIN_MIN || Dw < RKG_DISP_MPO_WIN_MIN ||
      Dh < RKG_DISP_MPO_WIN_MIN) {
    return RkgDispMpoWinReject(Out, RKG_DISP_MPO_WIN_REJ_MIN);
  }
  // 降采样（裁剪之后）的源宽必须是偶数：Esmart 的硬件要求，奇数时画面右半边取到下一行
  if (Sw > Dw && (Sw & 1u) != 0u) {
    return RkgDispMpoWinReject(Out, RKG_DISP_MPO_WIN_REJ_ODD);
  }
  if (RkgDispMpoWinScaleAxis(Sw, Dw, &Fx, &Mx) == 0u || RkgDispMpoWinScaleAxis(Sh, Dh, &Fy, &My) == 0u) {
    return RkgDispMpoWinReject(Out, RKG_DISP_MPO_WIN_REJ_SCALE);
  }
  // 扫描地址按主线 vop2_plane_atomic_update 从分配首地址算：列 = 源矩形左边 + 左裁剪，行 = 要扫的首行；
  // 垂直翻转时首行是要扫区域的最后一行，硬件从它起逐行向上取 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1293-1307]。
  // 翻转时目标被裁掉的上边对应源的下边：裁剪偏移 Sy 从源矩形的下边起算，要扫的区域是
  // [SrcBottom − Sy − Sh, SrcBottom − Sy)；不翻转时是 [SrcTop + Sy, SrcTop + Sy + Sh)。
  X = (uint32_t)In->SrcLeft + Sx;
  Top = (In->FlipVertical != 0u) ? ((uint32_t)In->SrcBottom - Sy - Sh) : ((uint32_t)In->SrcTop + Sy);
  First = (In->FlipVertical != 0u) ? (Top + Sh - 1u) : Top;
  Mst = In->Pa + (uint64_t)First * In->Pitch + (uint64_t)X * 4u;
  // 要扫区域的最后一个字节也要在 4 GiB 之内（与换基址同一套约束）[EXT-VOP]。
  if (Mst >= RKG_DISP_PA_MAX ||
      In->Pa + (uint64_t)(Top + Sh - 1u) * In->Pitch + (uint64_t)(X + Sw) * 4u > RKG_DISP_PA_MAX) {
    return RkgDispMpoWinReject(Out, RKG_DISP_MPO_WIN_REJ_PA);
  }

  // ---- 填表 ----
  Base = Win.Offset;
  P.Result = RKG_DISP_MPO_WIN_OK;
  P.SrcX = X;
  P.SrcY = Top;
  P.SrcW = Sw;
  P.SrcH = Sh;
  P.DstX = Dx;
  P.DstY = Dy;
  P.DstW = Dw;
  P.DstH = Dh;
  P.Mst = (uint32_t)Mst;
  P.ActInfo = ((Sh - 1u) << 16) | (Sw - 1u);
  P.DspInfo = ((Dh - 1u) << 16) | (Dw - 1u);
  P.DspSt = (Dy << 16) | Dx;
  P.SclFactor = (Fy << 16) | Fx;
  P.SclCtrl = (Mx | (RkgDispCalcMpoSclFilter(Mx, 1u, In->StretchQuality) << 2u)) |
              ((My | (RkgDispCalcMpoSclFilter(My, 0u, In->StretchQuality) << 2u)) << 4u);
  P.FormatCode = Code;
  P.RbSwap = RbSwap;
  P.Writes = RKG_DISP_MPO_WIN_WRITES;

  P.W[0].Off = Base + RKG_DISP_WIN_SCL_FACTOR_OFF;
  P.W[0].Mask = RKG_DISP_LAYER_ANY;
  P.W[0].Val = P.SclFactor;
  P.W[1].Off = Base + RKG_DISP_WIN_SCL_CTRL_OFF;
  P.W[1].Mask = RKG_DISP_MPO_WIN_ESMART_SCL_MASK;
  P.W[1].Val = P.SclCtrl;
  P.W[2].Off = Base + RKG_DISP_WIN_CTRL1_OFF;
  P.W[2].Mask = RKG_DISP_MPO_WIN_CTRL1_MASK;
  P.W[2].Val = ((In->FlipVertical != 0u) ? 0x80000000u : 0u) | (In->UvId << 12) | (In->YrgbId << 4);
  P.W[3].Off = Base + RKG_DISP_WIN_REGION0_CTRL_OFF;
  P.W[3].Mask = RKG_DISP_MPO_WIN_ESMART_FMT_MASK;
  P.W[3].Val = P.FormatCode | ((RbSwap != 0u) ? RKG_DISP_MPO_WIN_RB_SWAP_MASK : 0u);
  P.W[4].Off = Base + RKG_DISP_WIN_VIR_OFF;
  P.W[4].Mask = RKG_DISP_LAYER_ANY;
  P.W[4].Val = In->Pitch / 4u;                    // VIR 的单位是 32 位字
  P.W[5].Off = Base + RKG_DISP_WIN_YRGB_MST_OFF;
  P.W[5].Mask = RKG_DISP_LAYER_ANY;
  P.W[5].Val = P.Mst;
  P.W[6].Off = Base + RKG_DISP_WIN_ACT_INFO_OFF;
  P.W[6].Mask = RKG_DISP_LAYER_ANY;
  P.W[6].Val = P.ActInfo;
  P.W[7].Off = Base + RKG_DISP_WIN_DSP_INFO_OFF;
  P.W[7].Mask = RKG_DISP_LAYER_ANY;
  P.W[7].Val = P.DspInfo;
  P.W[8].Off = Base + RKG_DISP_WIN_DSP_ST_OFF;
  P.W[8].Mask = RKG_DISP_LAYER_ANY;
  P.W[8].Val = P.DspSt;
  P.W[9].Off = Base + RKG_DISP_WIN_REGION0_CTRL_OFF;
  P.W[9].Mask = RKG_DISP_LAYER_WIN_EN;
  P.W[9].Val = RKG_DISP_LAYER_WIN_EN;             // 开窗口放在最后
  // R2Y 与 CSC 按本口线路编码随整张表一起写，与主线在同一次平面更新里写 CSC 的做法相同
  // [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1475]：输出 YCbCr 时窗口把 RGB 转成 YCbCr；
  // RGB 时 R2Y 清 0，CSC 写 BT709L（与固件写的值相同，R2Y 为 0 时不起作用）。
  P.W[10].Off = Base + RKG_DISP_WIN_CTRL0_OFF;
  P.W[10].Mask = RKG_DISP_MPO_WIN_CTRL0_MASK;
  P.W[10].Val = (In->Encoding != RKG_DISP_MPO_WIRE_RGB)
                    ? (RKG_DISP_WIN_CTRL0_R2Y | ((In->Csc << RKG_DISP_WIN_CTRL0_CSC_SHIFT) & RKG_DISP_WIN_CTRL0_CSC_MASK))
                    : RKG_DISP_LAYER_CTRL0_CSC709L;
  // 总线号：每帧写，与主线每次平面更新写 AXI_BUS_ID 相同 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1352-1356]。
  P.W[11].Off = Base + RKG_DISP_WIN_AXI_CTRL_OFF;
  P.W[11].Mask = RKG_DISP_MPO_AXI_BUS_MASK;
  P.W[11].Val = (In->Bus & 1u) << 1u;

  *Out = P;
  return P.Result;
}

// 关一个 Esmart 窗口：两笔读改写。第 1 笔 REGION0_CTRL 清 WIN_EN 与 UV 交换，第 2 笔 CTRL0 清 Y2R。格式位与色度
// 隔行位保持现值（格式码由下一个打开这个窗口的写表写全），CSC 字段也保持现值（R2Y 清 0 后它不起作用）。
// 清 UV 交换与 Y2R 的原因：同一个窗口在相邻两帧可能承载 RGB 与 YUV 平面（第一个口的两层会在 Esmart 与 Cluster 之间
// 换窗口），停设备、交回固件与第一个口换回 ESMART2 桌面之前都先关叠加窗口；桌面窗口的写表不管这两位，留着会让
// 桌面按 YUV 解读 RGB 数据。顺序与绑定相反（先关窗口再动共享寄存器），撤回表第 1、2 步就是这两件事 [DSP-SCAN-CURS]。
uint32_t
RkgDispCalcMpoWinCloseWrites (uint32_t Window, RKG_DISP_WIN_WRITE *Out, uint32_t Max)
{
  RKG_DISP_LAYER_WIN Win;

  // 两笔要一起写：容量不够时一笔都不写，免得关掉窗口却把 YUV 专用位留在寄存器里
  if (Out == NULL || Max < 2u || RkgDispMpoWinIsEsmart(Window) == 0u ||
      RkgDispCalcLayerWindow(Window, &Win) == 0u) {
    return 0u;
  }
  Out[0].Off = Win.Offset + RKG_DISP_WIN_REGION0_CTRL_OFF;
  Out[0].Mask = RKG_DISP_LAYER_WIN_EN | RKG_DISP_LAYER_UV_SWAP;
  Out[0].Val = 0u;
  Out[1].Off = Win.Offset + RKG_DISP_WIN_CTRL0_OFF;
  Out[1].Mask = RKG_DISP_MPO_WIN_Y2R;
  Out[1].Val = 0u;
  return 2u;
}

// ---- 混合器的取值（照 Linux vop2_parse_alpha） ----------------------------------------------------------------------
// 四个寄存器同一种位域：bit0 color_mode、bit1 alpha_mode、[3:2] blend_mode、bit4 alpha_cal_mode、[7:5] factor_mode、
// bit8 alpha_en、bit9 src_dst_swap、[23:16] 全局 Alpha [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:21-39]。
// 枚举值：color_mode 0 预乘、1 非预乘；blend_mode 0 全局、1 逐像素、2 逐像素乘全局；alpha_cal_mode 0 饱和、1 不饱和；
// 源颜色的 factor 用 SRC_FAC_ALPHA_ONE（1）与 SRC_FAC_ALPHA_SRC_GLOBAL（5），其余三个寄存器的 factor 用 ALPHA_ONE（1）与
// ALPHA_SRC_INVERSE（3）[参考: ext-src/linux-mainline-vop2/rockchip_drm_vop.h 的 enum alpha_mode、global_blend_mode、
// alpha_cal_mode、color_mode、factor_mode]
// [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.h:379-394]。下面逐行照 vop2_parse_alpha 写
// [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:1804-1861]。
#define RKG_DISP_MPO_A_COLOR_NO_PREMUL  1u
#define RKG_DISP_MPO_A_BLEND_GLOBAL     0u
#define RKG_DISP_MPO_A_BLEND_PIX        1u
#define RKG_DISP_MPO_A_BLEND_PIX_GLB    2u
#define RKG_DISP_MPO_A_CAL_NO_SAT       1u
#define RKG_DISP_MPO_A_FAC_ONE          1u
#define RKG_DISP_MPO_A_FAC_SRC_INVERSE  3u
#define RKG_DISP_MPO_A_FAC_SRC_GLOBAL   5u

static uint32_t
RkgDispMpoAlphaWord (uint32_t ColorMode, uint32_t BlendMode, uint32_t CalMode, uint32_t Factor, uint32_t AlphaEn,
                     uint32_t Glb)
{
  return (ColorMode & 1u) | ((BlendMode & 3u) << 2u) | ((CalMode & 1u) << 4u) | ((Factor & 7u) << 5u) |
         ((AlphaEn & 1u) << 8u) | ((Glb & 0xFFu) << 16u);
}

uint32_t
RkgDispCalcMpoAlpha (const RKG_DISP_MPO_ALPHA_CFG *Cfg, uint32_t *Out)
{
  uint32_t SrcGlbEn;
  uint32_t DstGlbEn;
  uint32_t SrcColorMode;
  uint32_t DstColorMode;
  uint32_t SrcBlend;
  uint32_t SrcFactor;
  uint32_t SrcColorModeUsed;
  uint32_t DstAlphaBlend;

  if (Cfg == NULL || Out == NULL) {
    return 0u;
  }
  // is_opaque(a) = (a >> 8) == 0xff；全局 Alpha 不是不透明时才算"开了全局 Alpha"
  SrcGlbEn = ((Cfg->SrcGlobal >> 8u) == 0xFFu) ? 0u : 1u;
  DstGlbEn = ((Cfg->DstGlobal >> 8u) == 0xFFu) ? 0u : 1u;
  SrcColorMode = (Cfg->SrcPremul != 0u) ? 0u : RKG_DISP_MPO_A_COLOR_NO_PREMUL;
  DstColorMode = (Cfg->DstPremul != 0u) ? 0u : RKG_DISP_MPO_A_COLOR_NO_PREMUL;
  if (Cfg->SrcPixelAlpha == 0u) {
    SrcBlend = RKG_DISP_MPO_A_BLEND_GLOBAL;
    SrcColorModeUsed = SrcColorMode;
    SrcFactor = RKG_DISP_MPO_A_FAC_SRC_GLOBAL;
  } else if (SrcGlbEn == 0u) {
    SrcBlend = RKG_DISP_MPO_A_BLEND_PIX;
    SrcColorModeUsed = SrcColorMode;
    SrcFactor = RKG_DISP_MPO_A_FAC_ONE;
  } else {
    SrcBlend = RKG_DISP_MPO_A_BLEND_PIX_GLB;
    SrcColorModeUsed = 0u;                          // ALPHA_SRC_PRE_MUL
    SrcFactor = RKG_DISP_MPO_A_FAC_SRC_GLOBAL;
  }
  DstAlphaBlend = (Cfg->DstPixelAlpha != 0u && DstGlbEn == 0u) ? RKG_DISP_MPO_A_BLEND_PIX
                                                                 : RKG_DISP_MPO_A_BLEND_PIX_GLB;
  Out[0] = RkgDispMpoAlphaWord(SrcColorModeUsed, SrcBlend, 0u, SrcFactor, 1u, Cfg->SrcGlobal >> 8u);   // src_color
  Out[1] = RkgDispMpoAlphaWord(DstColorMode, RKG_DISP_MPO_A_BLEND_GLOBAL, 0u, RKG_DISP_MPO_A_FAC_SRC_INVERSE, 0u,
                               Cfg->DstGlobal >> 8u);                                                    // dst_color
  Out[2] = RkgDispMpoAlphaWord(0u, SrcBlend, 0u, RKG_DISP_MPO_A_FAC_ONE, 0u, 0u);                        // src_alpha
  Out[3] = RkgDispMpoAlphaWord(0u, DstAlphaBlend, RKG_DISP_MPO_A_CAL_NO_SAT, RKG_DISP_MPO_A_FAC_SRC_INVERSE, 0u,
                               0u);                                                                      // dst_alpha
  return RKG_DISP_MPO_MIX_COUNT;
}

// 平面混合值到 vop2_setup_alpha 那一支入参的对应（窗口在本口第二个槽及以上，最底层没有全局 Alpha）：
//   Blend = 1（DXGK_MULTIPLANE_OVERLAY_BLEND_ALPHABLEND，预乘 Alpha）：源预乘、用像素 Alpha，即 DRM 的
//     DRM_MODE_BLEND_PREMULTI 加带 Alpha 的格式；"Cd = Cs + (1 - As) * Cd"。
//   Blend = 0（不透明）：源不用像素 Alpha，即 DRM 里不带 Alpha 的格式（全局 Alpha 0xFF 时源整块盖住下层）。
// 两支的目标都按预乘、目标像素 Alpha 往上一级传，全局 Alpha 都是不透明（WDK 的平面属性里没有全局 Alpha）。
// 与参考不同的一处：Linux 对 Cluster 窗口一律用像素 Alpha（"Mix output data only have pixel alpha"）
// [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:2035-2040]；本驱动 Blend = 0 时 Cluster 窗口同样不用像素 Alpha：
// X8R8G8B8 与视频平面的缓冲按 ARGB8888 取数，Alpha 字节没有约定，用它会让不透明的平面透出下层。
// 第三种取值 RKG_DISP_MPO_DESK_HIDDEN 只给桌面窗口用：层 0 列在平面表里而关着（系统只让叠加层显示）时，桌面窗口仍开着、
// 仍扫上一帧，但它现在在叠加层之上，必须不遮挡：按 Linux 平面 Alpha 为 0、格式不带 Alpha 的那一组配（源全局 Alpha 0，
// 源的颜色与 Alpha 都乘 0，下层原样透出），没有平面覆盖的地方露出背景色（黑）。
uint32_t
RkgDispCalcMpoBlendAlpha (uint32_t Blend, uint32_t *Out)
{
  RKG_DISP_MPO_ALPHA_CFG Cfg;

  if (Out == NULL || Blend > RKG_DISP_MPO_DESK_HIDDEN) {
    return 0u;
  }
  Cfg.SrcPremul = 1u;
  Cfg.DstPremul = 1u;
  Cfg.SrcPixelAlpha = (Blend == RKG_DISP_MPO_BLEND_ALPHA) ? 1u : 0u;
  Cfg.DstPixelAlpha = 1u;
  Cfg.SrcGlobal = (Blend == RKG_DISP_MPO_DESK_HIDDEN) ? 0u : 0xFFFFu;
  Cfg.DstGlobal = 0xFFFFu;
  return RkgDispCalcMpoAlpha(&Cfg, Out);
}

// 桌面窗口（层 0）这一帧用哪种混合（规则见 dispout_mpo.h）。
uint32_t
RkgDispCalcMpoDeskBlend (uint32_t Layer0, uint32_t OverlaysOpen)
{
  if (OverlaysOpen == 0u) {
    return 0u;                                    // 没有叠加层：桌面之下只有背景，桌面一律不透明
  }
  if (Layer0 == RKG_DISP_MPO_DESK_HIDDEN || Layer0 == RKG_DISP_MPO_BLEND_ALPHA) {
    return Layer0;
  }
  return 0u;
}

// 层 0 在这一次平面表里的状态，后面各帧沿用：Listed 的位 0 表示表里有层 0，On 的位 0 表示它开着，
// Blend 是层 0 平面属性的混合值（开着时才读）。列着而关着 → 隐藏；列着而开着 → 预乘 Alpha 或不透明；
// 没列 → 沿用 Prev（这次不动这一层，桌面窗口还按上一次的状态混合）。Next 非空时写进结论，回值同结论。
// 列出叠加层的翻页与只提层 0 的翻页都调这一个函数：两条路对层 0 用同一条规则。
uint32_t
RkgDispCalcMpoLayer0Plan (uint32_t Listed, uint32_t On, uint32_t Blend, uint32_t Prev, uint32_t *Next)
{
  uint32_t L0;

  if ((Listed & 1u) == 0u) {
    L0 = Prev;
  } else if ((On & 1u) == 0u) {
    L0 = RKG_DISP_MPO_DESK_HIDDEN;
  } else {
    L0 = (Blend == RKG_DISP_MPO_BLEND_ALPHA) ? RKG_DISP_MPO_BLEND_ALPHA : 0u;
  }
  if (Next != NULL) {
    *Next = L0;
  }
  return L0;
}

// Cluster 窗口自己的混合级（CLUSTERn_MIX_*，0x610 + n × 0x10 起四个寄存器）：单窗口模式下 win0 是目标、win1 是全 0 的源，
// 目标的像素 Alpha 原样往主混合器传，目标全局 Alpha 取平面的 Alpha（WDK 没有平面全局 Alpha，按不透明）。照 Linux
// vop2_setup_cluster_alpha 每次提交都写 [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:1893-1954、2365-2374]。
// 回笔数：Cluster1～3 是 4，其余窗口 0。
uint32_t
RkgDispCalcMpoClusterMixWrites (uint32_t Win, RKG_DISP_WIN_WRITE *Out, uint32_t Max)
{
  RKG_DISP_MPO_ALPHA_CFG Cfg;
  uint32_t               V[RKG_DISP_MPO_MIX_COUNT];
  uint32_t               Base;
  uint32_t               I;

  if (Out == NULL || Max < RKG_DISP_MPO_MIX_COUNT) {
    return 0u;
  }
  switch (Win) {
    case RKG_DISP_WIN_CLUSTER1:
      Base = RKG_DISP_MPO_CLMIX_BASE + 1u * RKG_DISP_MIX_ALPHA_STEP;
      break;
    case RKG_DISP_WIN_CLUSTER2:
      Base = RKG_DISP_MPO_CLMIX_BASE + 2u * RKG_DISP_MIX_ALPHA_STEP;
      break;
    case RKG_DISP_WIN_CLUSTER3:
      Base = RKG_DISP_MPO_CLMIX_BASE + 3u * RKG_DISP_MIX_ALPHA_STEP;
      break;
    default:
      return 0u;
  }
  Cfg.SrcPremul = 0u;
  Cfg.DstPremul = 0u;
  Cfg.SrcPixelAlpha = 0u;
  Cfg.DstPixelAlpha = 1u;
  Cfg.SrcGlobal = 0u;
  Cfg.DstGlobal = 0xFFFFu;
  (void)RkgDispCalcMpoAlpha(&Cfg, V);
  for (I = 0u; I < RKG_DISP_MPO_MIX_COUNT; I++) {
    Out[I].Off = Base + I * 4u;
    Out[I].Mask = RKG_DISP_LAYER_ANY;
    Out[I].Val = V[I];
  }
  return RKG_DISP_MPO_MIX_COUNT;
}

// 一个混合器的四笔写。偏移必须是 0x650 起每 0x10 一组的七组之一；0 表示这个窗口在本口首槽、不经混合器，没有要写的。
// 取值按 RkgDispCalcMpoBlendAlpha：不透明 0x00FF01A0、0x00FF0060、0x20、0x74；预乘 Alpha 0x00FF0124、0x00FF0060、
// 0x24、0x74（与光标绑定写的值相同）。
uint32_t
RkgDispCalcMpoMixerWrites (uint32_t MixerOff, uint32_t Blend, RKG_DISP_WIN_WRITE *Out, uint32_t Max)
{
  uint32_t Alpha[RKG_DISP_MPO_MIX_COUNT];
  uint32_t Off;
  uint32_t Val;
  uint32_t I;

  if (Out == NULL || Max < RKG_DISP_MPO_MIX_COUNT || RkgDispCalcMpoBlendAlpha(Blend, Alpha) == 0u) {
    return 0u;
  }
  if (MixerOff == 0u) {
    return 0u;                                    // 本口首槽的窗口不经混合器：没有要写的
  }
  if (MixerOff < RKG_DISP_MIX_ALPHA_BASE ||
      MixerOff > RKG_DISP_MIX_ALPHA_BASE + (RKG_DISP_VOP2_NR_MIXERS - 1u) * RKG_DISP_MIX_ALPHA_STEP ||
      ((MixerOff - RKG_DISP_MIX_ALPHA_BASE) % RKG_DISP_MIX_ALPHA_STEP) != 0u) {
    return 0u;
  }
  for (I = 0u; I < RKG_DISP_MPO_MIX_COUNT; I++) {
    Off = MixerOff + I * 4u;
    Val = Alpha[I];
    Out[I].Off = Off;
    Out[I].Mask = RKG_DISP_LAYER_ANY;
    Out[I].Val = Val;
  }
  return RKG_DISP_MPO_MIX_COUNT;
}

// 上面结果码的固定英文说明（日志与诊断用）。不认识的值返回 "unknown"。
const char *
RkgDispCalcMpoWinName (uint32_t Result)
{
  switch (Result) {
    case RKG_DISP_MPO_WIN_OK:
      return "ok";
    case RKG_DISP_MPO_WIN_REJ_PARAM:
      return "bad parameter";
    case RKG_DISP_MPO_WIN_REJ_WINDOW:
      return "the window is not one of the esmart windows";
    case RKG_DISP_MPO_WIN_REJ_FORMAT:
      return "the format is not one of the three 32-bit rgb formats";
    case RKG_DISP_MPO_WIN_REJ_RECT:
      return "the source rect is negative, empty or larger than 4096x4320, or the mode is empty";
    case RKG_DISP_MPO_WIN_REJ_OUT:
      return "the destination rect is entirely outside the mode";
    case RKG_DISP_MPO_WIN_REJ_MIN:
      return "the clipped source or destination is smaller than 4x4";
    case RKG_DISP_MPO_WIN_REJ_PITCH:
      return "the pitch is 0, not a multiple of 4, or shorter than one source row";
    case RKG_DISP_MPO_WIN_REJ_PA:
      return "the scan address is 0, not page aligned, or the window runs past 4 GiB";
    case RKG_DISP_MPO_WIN_REJ_IDS:
      return "a read channel id is 0 or above 0xE, or the two ids of the window are equal";
    case RKG_DISP_MPO_WIN_REJ_SCALE:
      return "the scale factor is outside 1/8 to 8";
    case RKG_DISP_MPO_WIN_REJ_ODD:
      return "the source width is odd in a downscale";
    case RKG_DISP_MPO_WIN_REJ_ALLOC:
      return "the source rect runs past the allocation, or the allocation size is 0";
    default:
      return "unknown";
  }
}

// 窗口编号（RKG_DISP_WIN_*）的英文名，日志用；与上面的结果码名是两套编号，不能混用。
// 编号 0 就是 CLUSTER0，照写它的名字；不认识的编号回 "none"。"没有窗口"另给有效位（日志记录填
// RKG_DISP_MPO_LOG_WIN_NONE），不拿 0 顶替，调用方也不要拿 0 当没有窗口。
const char *
RkgDispCalcMpoWinLabel (uint32_t Window)
{
  switch (Window) {
    case RKG_DISP_WIN_CLUSTER0:
      return "CLUSTER0";
    case RKG_DISP_WIN_CLUSTER1:
      return "CLUSTER1";
    case RKG_DISP_WIN_CLUSTER2:
      return "CLUSTER2";
    case RKG_DISP_WIN_CLUSTER3:
      return "CLUSTER3";
    case RKG_DISP_WIN_ESMART0:
      return "ESMART0";
    case RKG_DISP_WIN_ESMART1:
      return "ESMART1";
    case RKG_DISP_WIN_ESMART2:
      return "ESMART2";
    case RKG_DISP_WIN_ESMART3:
      return "ESMART3";
    default:
      return "none";
  }
}

// =====================================================================================================================
// 启用的三条核对与三笔读改写
// =====================================================================================================================
// 一个窗口在 SMART_DLY_NUM 里的字节序：ESMART0 [7:0]、ESMART1 [15:8]、ESMART2 [23:16]、ESMART3 [31:24]。
// 不是 Esmart 窗口时返回 0xFFFFFFFF（没有这一字节）[EXT-VOP]。
static uint32_t
RkgDispMpoDlyShift (uint32_t Win)
{
  switch (Win) {
    case RKG_DISP_WIN_ESMART0:
      return 0u;
    case RKG_DISP_WIN_ESMART1:
      return 8u;
    case RKG_DISP_WIN_ESMART2:
      return 16u;
    case RKG_DISP_WIN_ESMART3:
      return 24u;
    default:
      return 0xFFFFFFFFu;
  }
}

// 启用前的三条只读核对，顺序与驱动的检查顺序相同：窗口状态、电源域、读通道号。先命中的那条就是结果。
// 窗口开着时它可能正在取数，改读通道号会让画面错乱 [EXT-VOP]；
// 电源域关着时写窗口读不回；同一条总线上的读通道号必须互不相同，桌面窗口正在取数、本驱动不改它的号。
uint32_t
RkgDispCalcMpoPoolOpen (const RKG_DISP_MPO_OPEN_IN *In)
{
  if (In == NULL) {
    return RKG_DISP_MPO_OPEN_PARAM;
  }
  if (In->WinEn != 0u) {
    return RKG_DISP_MPO_OPEN_WIN_EN;
  }
  if (((In->SysPdCtrl >> RKG_DISP_VOP2_SYS_PD_EN_BIT) & 1u) != 0u ||
      ((In->SysStatus0 >> RKG_DISP_VOP2_ESMART_PD_STATUS_BIT) & 1u) != 0u) {
    return RKG_DISP_MPO_OPEN_PD;
  }
  if (In->OverBus == In->DeskBus &&
      (In->OverYrgbId == In->DeskYrgbId || In->OverYrgbId == In->DeskUvId ||
       In->OverUvId == In->DeskYrgbId || In->OverUvId == In->DeskUvId)) {
    return RKG_DISP_MPO_OPEN_IDS;
  }
  return RKG_DISP_MPO_OPEN_OK;
}

// 三笔读改写：CTRL1 的两个读通道号、AXI_CTRL 的总线号、SMART_DLY_NUM 的本窗口那一字节。三笔都先读整字再改，
// 只动本窗口那几位：同一寄存器里还有别人的位与另外三个 ESMART 的延迟。
uint32_t
RkgDispCalcMpoEnableIds (const RKG_DISP_MPO_ENABLE_IN *In, RKG_DISP_MPO_ENABLE_OUT *Out)
{
  static const RKG_DISP_MPO_ENABLE_OUT Zero = { 0u };
  RKG_DISP_MPO_ENABLE_OUT              R;
  uint32_t                             Shift;

  if (Out == NULL) {
    return RKG_DISP_MPO_R_PARAM;
  }
  *Out = Zero;
  if (In == NULL) {
    return RKG_DISP_MPO_R_PARAM;
  }
  Shift = RkgDispMpoDlyShift(In->Win);
  if (Shift == 0xFFFFFFFFu) {
    return RKG_DISP_MPO_R_PARAM;
  }
  R.New1 = (In->Ctrl1 & ~RKG_DISP_MPO_READ_ID_MASK) | (In->YrgbId << RKG_DISP_MPO_READ_YRGB_SHIFT) |
           (In->UvId << RKG_DISP_MPO_READ_UV_SHIFT);
  R.NewAxi = (In->Axi & ~RKG_DISP_MPO_AXI_BUS_MASK) | ((In->Bus & 1u) << 1u);
  R.NewDly = (In->Dly & ~(0xFFu << Shift)) | (RKG_DISP_MPO_SMART_DLY << Shift);
  R.AxiWrite = (R.NewAxi != In->Axi) ? 1u : 0u;
  R.DlyWrite = (R.NewDly != In->Dly) ? 1u : 0u;
  R.Byte = Shift / 8u;
  *Out = R;
  return RKG_DISP_MPO_R_OK;
}

uint32_t
RkgDispCalcMpoPoolInit (uint32_t Win, uint32_t Dly, RKG_DISP_MPO_POOL_INIT *Out)
{
  static const RKG_DISP_MPO_POOL_INIT Zero = { 0u };
  uint32_t                            Shift;
  uint32_t                            New;

  if (Out == NULL) {
    return RKG_DISP_MPO_R_PARAM;
  }
  *Out = Zero;
  if (RkgDispCalcMpoWinIsCluster(Win) != 0u) {
    return RKG_DISP_MPO_R_OK;                    // Cluster 没有一次性写
  }
  Shift = RkgDispMpoDlyShift(Win);
  if (Shift == 0xFFFFFFFFu) {
    return RKG_DISP_MPO_R_PARAM;
  }
  Out->Byte = Shift / 8u;
  New = (Dly & ~(0xFFu << Shift)) | (RKG_DISP_MPO_SMART_DLY << Shift);
  if (New != Dly) {
    Out->W[0].Off = RKG_DISP_MPO_SMART_DLY_OFF;
    Out->W[0].Mask = RKG_DISP_LAYER_ANY;
    Out->W[0].Val = New;
    Out->Writes = 1u;
  }
  return RKG_DISP_MPO_R_OK;
}

// =====================================================================================================================
// 多平面翻页：两个平面一笔提交
// =====================================================================================================================
// 写清单由三部分组成：第 0 笔是桌面窗口的 REGION0_YRGB_MST（翻页本体写同一个寄存器的同一个值），中间 12 笔是
// 叠加平面的窗口写表，最后四笔是混合器。整张清单由同一笔 CFG_DONE 提交，所以叠加平面与桌面在
// 同一个帧起点换内容 [DSP-SCAN-CURS]。
//
// 拒绝的字段怎么分辨：窗口写表的 11 条拒绝码里，RKG_DISP_MPO_WIN_REJ_RECT 一个码盖住四种字段错（源左为负、
// 源上为负、宽高不为正、超过 4096×4320），另有一条盖住本口有效区为 0。写表只回一个码，日志要说出是哪一样，
// 所以 RkgDispCalcMpoWinRejectField 按写表同样的判序从入参再判一遍，只判"是哪一样"，不重算写值。
static const RKG_DISP_MPO_FLIP RkgDispMpoZeroFlip = { 0u };

// 拒绝：清空输出并回原因码。Field / Value 说明是哪一样与取值。
static uint32_t
RkgDispMpoFlipReject (RKG_DISP_MPO_FLIP *Out, uint32_t Reason, uint32_t Field, int32_t Value)
{
  int32_t  V = Value;
  uint32_t P = Out->Plane;
  uint32_t L = Out->Layer;

  *Out = RkgDispMpoZeroFlip;
  Out->Result = Reason;
  Out->Plane = P;
  Out->Layer = L;
  Out->Field = Field;
  Out->Value = V;
  return Reason;
}

// 目标矩形按本口有效区裁一遍：只给 RkgDispCalcMpoWinRejectField 分辨字段用，不产出几何——写表仍是唯一的写入来源，
// 这里只回答"哪一样不合"。两个轴的返回值是裁剪后落在屏内的长度（整块在屏外时小于等于 0）。
static void
RkgDispMpoWinClipProbe (const RKG_DISP_MPO_WIN_IN *In, int64_t *ClipX, int64_t *ClipY)
{
  int64_t Lo;
  int64_t Hi;

  Lo = ((int64_t)In->DstLeft > 0) ? (int64_t)In->DstLeft : 0;
  Hi = ((int64_t)In->DstRight < (int64_t)In->ScreenW) ? (int64_t)In->DstRight : (int64_t)In->ScreenW;
  *ClipX = Hi - Lo;
  Lo = ((int64_t)In->DstTop > 0) ? (int64_t)In->DstTop : 0;
  Hi = ((int64_t)In->DstBottom < (int64_t)In->ScreenH) ? (int64_t)In->DstBottom : (int64_t)In->ScreenH;
  *ClipY = Hi - Lo;
}

// 裁剪后要扫的源长：与写表裁剪的算式相同（源按目标被裁掉的比例前移并缩短，向下取整，至少 1 像素）。
static int64_t
RkgDispMpoWinProbeSrcLen (int32_t Dst0, int32_t Dst1, int32_t Src0, int32_t Src1, int64_t Clip)
{
  int64_t Span = (int64_t)Dst1 - (int64_t)Dst0;
  int64_t SrcSpan = (int64_t)Src1 - (int64_t)Src0;
  int64_t Len;

  if (Span <= 0 || SrcSpan <= 0 || Clip <= 0) {
    return 0;
  }
  Len = (Clip * SrcSpan) / Span;
  if (Len < 1) {
    Len = 1;
  }
  if (Len > SrcSpan) {
    Len = SrcSpan;
  }
  return Len;
}

uint32_t
RkgDispCalcMpoWinRejectField (const RKG_DISP_MPO_WIN_IN *In, uint32_t Result, uint32_t *Field, int32_t *Value)
{
  uint32_t F = RKG_DISP_MPO_WF_NONE;
  int32_t  V = 0;
  int64_t  ClipX = 0;
  int64_t  ClipY = 0;
  int64_t  SrcX;
  int64_t  SrcY;
  int64_t  Fx;
  int64_t  Fy;

  if (Field != NULL) {
    *Field = RKG_DISP_MPO_WF_NONE;
  }
  if (Value != NULL) {
    *Value = 0;
  }
  if (In == NULL) {
    return RKG_DISP_MPO_WF_NONE;
  }
  switch (Result) {
    case RKG_DISP_MPO_WIN_REJ_WINDOW:
      F = RKG_DISP_MPO_WF_WINDOW;
      V = (int32_t)In->Window;
      break;
    case RKG_DISP_MPO_WIN_REJ_FORMAT:
      F = RKG_DISP_MPO_WF_FORMAT;
      V = (int32_t)In->Format;
      break;
    case RKG_DISP_MPO_WIN_REJ_RECT:
      // 判序与 RkgDispCalcMpoWindowWrites 相同：先左上为负、再宽高不为正、再有效区为 0、最后超出上限。
      if (In->SrcLeft < 0) {
        F = RKG_DISP_MPO_WF_SRC_LEFT;
        V = In->SrcLeft;
      } else if (In->SrcTop < 0) {
        F = RKG_DISP_MPO_WF_SRC_TOP;
        V = In->SrcTop;
      } else if (In->SrcRight <= In->SrcLeft) {
        F = RKG_DISP_MPO_WF_SRC_W;
        V = In->SrcRight - In->SrcLeft;
      } else if (In->SrcBottom <= In->SrcTop) {
        F = RKG_DISP_MPO_WF_SRC_H;
        V = In->SrcBottom - In->SrcTop;
      } else if (In->ScreenW == 0u || In->ScreenH == 0u) {
        F = RKG_DISP_MPO_WF_SCREEN;
        V = (In->ScreenW == 0u) ? (int32_t)In->ScreenW : (int32_t)In->ScreenH;
      } else if ((uint32_t)(In->SrcRight - In->SrcLeft) > RKG_DISP_MPO_WIN_MAX_W) {
        F = RKG_DISP_MPO_WF_SRC_MAX;
        V = In->SrcRight - In->SrcLeft;
      } else {
        F = RKG_DISP_MPO_WF_SRC_MAX;
        V = In->SrcBottom - In->SrcTop;
      }
      break;
    case RKG_DISP_MPO_WIN_REJ_IDS:
      if (In->YrgbId == 0u || In->YrgbId > RKG_DISP_MPO_WIN_ID_MAX) {
        F = RKG_DISP_MPO_WF_IDS;
        V = (int32_t)In->YrgbId;
      } else if (In->UvId == 0u || In->UvId > RKG_DISP_MPO_WIN_ID_MAX) {
        F = RKG_DISP_MPO_WF_IDS_UV;
        V = (int32_t)In->UvId;
      } else {
        F = RKG_DISP_MPO_WF_IDS_SAME;
        V = (int32_t)In->YrgbId;
      }
      break;
    case RKG_DISP_MPO_WIN_REJ_PITCH:
      F = RKG_DISP_MPO_WF_PITCH;
      V = (int32_t)In->Pitch;
      break;
    case RKG_DISP_MPO_WIN_REJ_PA:
      // 地址是 64 位的：这里给低 32 位，日志另外把整个地址写出来。
      F = RKG_DISP_MPO_WF_PA;
      V = (int32_t)(uint32_t)(In->Pa & 0xFFFFFFFFu);
      break;
    case RKG_DISP_MPO_WIN_REJ_OUT:
      // 整块在屏外：报那个被裁成 0 或负的轴的长度（宽优先），屏宽高与目标矩形由调用方另外写进日志。
      RkgDispMpoWinClipProbe(In, &ClipX, &ClipY);
      F = RKG_DISP_MPO_WF_DST;
      V = (int32_t)((ClipX > 0) ? ClipY : ClipX);
      break;
    case RKG_DISP_MPO_WIN_REJ_MIN:
      RkgDispMpoWinClipProbe(In, &ClipX, &ClipY);
      F = RKG_DISP_MPO_WF_CLIP;
      V = (int32_t)((ClipX < ClipY) ? ((ClipX > 0) ? ClipX : 0) : ((ClipY > 0) ? ClipY : 0));
      break;
    case RKG_DISP_MPO_WIN_REJ_SCALE:
      // 倍率按 12 位小数的因子报（1.0 = 0x1000，与写进 SCL_FACTOR 的口径相同），取超出范围的那个轴。
      RkgDispMpoWinClipProbe(In, &ClipX, &ClipY);
      SrcX = RkgDispMpoWinProbeSrcLen(In->DstLeft, In->DstRight, In->SrcLeft, In->SrcRight, ClipX);
      SrcY = RkgDispMpoWinProbeSrcLen(In->DstTop, In->DstBottom, In->SrcTop, In->SrcBottom, ClipY);
      Fx = (ClipX > 0 && SrcX > 0) ? ((SrcX << 12) / ClipX) : 0;
      Fy = (ClipY > 0 && SrcY > 0) ? ((SrcY << 12) / ClipY) : 0;
      F = RKG_DISP_MPO_WF_SCALE;
      if (Fx != 0 && (Fx < 0x200 || Fx > 0x8000)) {
        V = (int32_t)Fx;
      } else {
        V = (int32_t)Fy;
      }
      break;
    case RKG_DISP_MPO_WIN_REJ_ALLOC:
      // 源矩形越出分配：报越出的那一边（右边优先），分配宽高由调用方另外写进日志。
      F = RKG_DISP_MPO_WF_ALLOC;
      V = (In->BufW == 0u || (uint32_t)In->SrcRight > In->BufW) ? In->SrcRight : In->SrcBottom;
      break;
    case RKG_DISP_MPO_WIN_REJ_ODD:
      // 降采样时源宽是奇数：报裁剪后的源宽。
      RkgDispMpoWinClipProbe(In, &ClipX, &ClipY);
      F = RKG_DISP_MPO_WF_ODD;
      V = (int32_t)RkgDispMpoWinProbeSrcLen(In->DstLeft, In->DstRight, In->SrcLeft, In->SrcRight, ClipX);
      break;
    case RKG_DISP_MPO_WIN_REJ_PARAM: {
      // 入参为空之外只有一处：半平面 YUV 平面没有色度起点。报色度起点（0），日志才有字段与取值
      RKG_DISP_MPO_YUV_FMT Fmt;

      if (RkgDispCalcMpoYuvFormat(In->Format, &Fmt) != 0u && Fmt.Planes == 2u && In->ChromaOffset == 0u) {
        F = RKG_DISP_MPO_WF_CHROMA_OFFSET;
        V = (int32_t)(uint32_t)In->ChromaOffset;
      }
      break;
    }
    default:
      F = RKG_DISP_MPO_WF_NONE;
      break;
  }
  if (Field != NULL) {
    *Field = F;
  }
  if (Value != NULL) {
    *Value = V;
  }
  return F;
}

const char *
RkgDispCalcMpoWinFieldName (uint32_t Field)
{
  switch (Field) {
    case RKG_DISP_MPO_WF_WINDOW:
      return "the window";
    case RKG_DISP_MPO_WF_FORMAT:
      return "the allocation format";
    case RKG_DISP_MPO_WF_SRC_LEFT:
      return "SrcRect.left";
    case RKG_DISP_MPO_WF_SRC_TOP:
      return "SrcRect.top";
    case RKG_DISP_MPO_WF_SRC_W:
      return "SrcRect width";
    case RKG_DISP_MPO_WF_SRC_H:
      return "SrcRect height";
    case RKG_DISP_MPO_WF_SRC_MAX:
      return "SrcRect size against 4096x4320";
    case RKG_DISP_MPO_WF_SCREEN:
      return "the mode width or height";
    case RKG_DISP_MPO_WF_DST:
      return "DstRect against the mode";
    case RKG_DISP_MPO_WF_CLIP:
      return "the clipped width or height against 4";
    case RKG_DISP_MPO_WF_PITCH:
      return "Pitch";
    case RKG_DISP_MPO_WF_PA:
      return "the scan address";
    case RKG_DISP_MPO_WF_IDS:
      return "the yrgb read id in CTRL1";
    case RKG_DISP_MPO_WF_IDS_UV:
      return "the uv read id in CTRL1";
    case RKG_DISP_MPO_WF_IDS_SAME:
      return "the two read ids in CTRL1 (they are the same)";
    case RKG_DISP_MPO_WF_SCALE:
      return "the scale factor (12-bit fraction, 0x1000 = 1.0)";
    case RKG_DISP_MPO_WF_ODD:
      return "the source width in a downscale (odd)";
    case RKG_DISP_MPO_WF_ALLOC:
      return "SrcRect against the allocation record";
    case RKG_DISP_MPO_WF_BLEND:
      return "the blender value (0x0 opaque, 0x1 premultiplied alpha)";
    case RKG_DISP_MPO_WF_FLIP:
      return "Flags (a cluster window takes no flip)";
    case RKG_DISP_MPO_WF_POWER:
      return "the cluster power-domain check (RKG_DISP_MPO_CL_PD_*)";
    case RKG_DISP_MPO_WF_LAYOUT:
      return "the allocation layout (0 linear, 1 afbc)";
    case RKG_DISP_MPO_WF_CHROMA_OFFSET:
      return "allocation chroma offset";
    case RKG_DISP_MPO_WF_COLOR_SPACE:
      return "ColorSpaceType";
    default:
      return "unknown";
  }
}

// Cluster 写表的拒绝码换到 Esmart 写表的那一套：两种表各有一条"窗口、格式、源矩形、目标出屏、行距、地址、
// 读通道号、倍率"，字段分辨共用 RkgDispCalcMpoWinRejectField。电源域那一条两种表不同，调用处单独给 WF_POWER。
static uint32_t
RkgDispMpoClToWinResult (uint32_t R)
{
  switch (R) {
    case RKG_DISP_MPO_CL_REJ_WINDOW: return RKG_DISP_MPO_WIN_REJ_WINDOW;
    case RKG_DISP_MPO_CL_REJ_FORMAT: return RKG_DISP_MPO_WIN_REJ_FORMAT;
    case RKG_DISP_MPO_CL_REJ_RECT:   return RKG_DISP_MPO_WIN_REJ_RECT;
    case RKG_DISP_MPO_CL_REJ_OUT:    return RKG_DISP_MPO_WIN_REJ_OUT;
    case RKG_DISP_MPO_CL_REJ_PITCH:  return RKG_DISP_MPO_WIN_REJ_PITCH;
    case RKG_DISP_MPO_CL_REJ_PA:     return RKG_DISP_MPO_WIN_REJ_PA;
    case RKG_DISP_MPO_CL_REJ_IDS:    return RKG_DISP_MPO_WIN_REJ_IDS;
    case RKG_DISP_MPO_CL_REJ_SCALE:  return RKG_DISP_MPO_WIN_REJ_SCALE;
    case RKG_DISP_MPO_CL_REJ_LAYOUT: return RKG_DISP_MPO_WIN_REJ_ALLOC;
    default:                         return RKG_DISP_MPO_WIN_REJ_PARAM;
  }
}

// 一个叠加平面按窗口类别与分配布局选写表并算好：Esmart 窗口 12 笔；Cluster 窗口线性 13 笔或 AFBC 20 笔。
// 核对与翻页调同一个函数（核对用占位地址试算），核对放行的平面翻页不会再按几何拒
// [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1098-1151、1330-1334：check 与 update 用同一份裁剪后的状态]。
// 返回 RKG_DISP_MPO_FL_OK 或拒绝码（FL_WINPLAN、FL_AFBC），Field/Value 是 RKG_DISP_MPO_WF_* 与取值；
// *Kind 返回 0 = Esmart、1 = 线性 Cluster、2 = AFBC Cluster（代号定义在层 0 的几何一节，两张试算共用）。

static uint32_t
RkgDispMpoPlaneTable (const RKG_DISP_MPO_WIN_IN *Over, uint32_t SysStatus0, RKG_DISP_MPO_OV_PLAN *Plan, uint32_t *Kind,
                      uint32_t *Field, int32_t *Value)
{
  RKG_DISP_MPO_CL_IN      Cl = { 0u };           // 纯函数文件不用 memset：声明时清零
  RKG_DISP_MPO_CL_AFBC_IN ClA = { 0u };
  RKG_DISP_MPO_AFBC_SRC   AfSrc;
  uint32_t                Sw;
  uint32_t                Sh;
  uint32_t                R;

  *Kind = RKG_DISP_MPO_KIND_ESMART;
  *Field = RKG_DISP_MPO_WF_NONE;
  *Value = 0;
  if (RkgDispCalcMpoWinIsCluster(Over->Window) == 0u) {
    // ---- Esmart：只扫线性。AFBC 的平面在这里拒，原因写出窗口与布局 ----
    if (Over->Layout == RKG_DISP_MPO_LAYOUT_AFBC) {
      *Field = RKG_DISP_MPO_WF_LAYOUT;
      *Value = (int32_t)Over->Layout;
      return RKG_DISP_MPO_FL_AFBC;
    }
    R = RkgDispCalcMpoWindowWrites(Over, &Plan->E);
    if (R != RKG_DISP_MPO_WIN_OK) {
      (void)RkgDispCalcMpoWinRejectField(Over, R, Field, Value);
      return RKG_DISP_MPO_FL_WINPLAN;
    }
    return RKG_DISP_MPO_FL_OK;
  }
  // ---- Cluster：线性的 Cluster 不收翻转位；AFBC 的旋转与翻转位在本表里也写 0，同样不收 ----
  if (Over->FlipVertical != 0u) {
    *Field = RKG_DISP_MPO_WF_FLIP;
    *Value = (int32_t)Over->FlipVertical;
    return RKG_DISP_MPO_FL_WINPLAN;
  }
  Sw = (Over->SrcRight > Over->SrcLeft) ? (uint32_t)(Over->SrcRight - Over->SrcLeft) : 0u;
  Sh = (Over->SrcBottom > Over->SrcTop) ? (uint32_t)(Over->SrcBottom - Over->SrcTop) : 0u;
  if (Over->Layout == RKG_DISP_MPO_LAYOUT_AFBC) {
    *Kind = RKG_DISP_MPO_KIND_AFBC;
    ClA.Window = Over->Window;                      // 两种入参的公共字段逐个搬
    ClA.Format = Over->Format;
    ClA.YrgbId = Over->YrgbId;
    ClA.UvId = Over->UvId;
    ClA.BufW = Over->BufW;
    ClA.BufH = Over->BufH;
    ClA.SrcLeft = Over->SrcLeft;
    ClA.SrcTop = Over->SrcTop;
    ClA.SrcW = Sw;
    ClA.SrcH = Sh;
    ClA.ScreenW = Over->ScreenW;
    ClA.ScreenH = Over->ScreenH;
    ClA.DstLeft = Over->DstLeft;
    ClA.DstTop = Over->DstTop;
    ClA.DstRight = Over->DstRight;
    ClA.DstBottom = Over->DstBottom;
    ClA.Pa = Over->Pa;
    ClA.SysStatus0 = SysStatus0;
    // 叠加窗口不隔行取（WIN_CTRL1 的 GT2/GT4 写 0）：隔行取只在竖向缩小 2 倍以上出现，核对先拒缩小，因此这里没有
    // 档位可传，AFBC 源矩形规则里按取行步长判顶边的那一条在叠加层上不会触发。
    ClA.Skip = 0u;
    ClA.CscWrite = 1u;                              // 叠加窗口的转换位随写表每帧写全
    ClA.Encoding = Over->Encoding;
    ClA.Csc = Over->Csc;
    R = RkgDispCalcMpoClusterAfbcWrites(&ClA, &Plan->A);
    if (R == RKG_DISP_MPO_CL_OK) {
      return RKG_DISP_MPO_FL_OK;
    }
    if (R == RKG_DISP_MPO_CL_REJ_POWER) {
      *Field = RKG_DISP_MPO_WF_POWER;
      *Value = (int32_t)Plan->A.Power;
    } else if (R == RKG_DISP_MPO_CL_REJ_LAYOUT) {
      *Field = RKG_DISP_MPO_WF_ALLOC;
      *Value = (int32_t)Sw;
      if (RkgDispMpoAfbcSource(Over->SrcLeft, Over->SrcTop, Sw, Sh, Over->BufW, Over->BufH, ClA.Skip, &AfSrc) == 0u) {
        *Value = (int32_t)AfSrc.Value;
        switch (AfSrc.Field) {
          case RKG_DISP_MPO_F_SRC_LEFT:
            *Field = RKG_DISP_MPO_WF_SRC_LEFT;
            break;
          case RKG_DISP_MPO_F_SRC_TOP:
            *Field = RKG_DISP_MPO_WF_SRC_TOP;
            break;
          case RKG_DISP_MPO_F_AFBC_TOP_GT4:
            *Field = RKG_DISP_MPO_WF_SRC_TOP;
            break;
          case RKG_DISP_MPO_F_AFBC_TOP_GT2:
            *Field = RKG_DISP_MPO_WF_SRC_TOP;
            break;
          default:
            break;                               // 越出分配或分配宽或高为 0：字段写分配与源矩形不符
        }
      }
    } else {
      (void)RkgDispCalcMpoWinRejectField(Over, RkgDispMpoClToWinResult(R), Field, Value);
    }
    return RKG_DISP_MPO_FL_WINPLAN;
  }
  *Kind = RKG_DISP_MPO_KIND_CL;
  Cl.Window = Over->Window;                         // 两种入参的公共字段逐个搬（WIN_IN 里多一个 FlipVertical）
  Cl.Format = Over->Format;
  Cl.YrgbId = Over->YrgbId;
  Cl.UvId = Over->UvId;
  Cl.Pitch = Over->Pitch;
  Cl.ScreenW = Over->ScreenW;
  Cl.ScreenH = Over->ScreenH;
  Cl.SrcLeft = Over->SrcLeft;
  Cl.SrcTop = Over->SrcTop;
  Cl.SrcRight = Over->SrcRight;
  Cl.SrcBottom = Over->SrcBottom;
  Cl.DstLeft = Over->DstLeft;
  Cl.DstTop = Over->DstTop;
  Cl.DstRight = Over->DstRight;
  Cl.DstBottom = Over->DstBottom;
  Cl.Pa = Over->Pa;
  Cl.SysStatus0 = SysStatus0;
  Cl.Skip = 0u;                                     // 叠加窗口不隔行取（WIN_CTRL1 的 GT2/GT4 写 0）
  Cl.BufW = Over->BufW;                             // 源矩形要在分配之内
  Cl.BufH = Over->BufH;
  Cl.CscWrite = 1u;                                 // 叠加窗口的转换位随写表每帧写全
  Cl.Encoding = Over->Encoding;
  Cl.Csc = Over->Csc;
  R = RkgDispCalcMpoClusterOpenWrites(&Cl, &Plan->C);
  if (R == RKG_DISP_MPO_CL_OK) {
    return RKG_DISP_MPO_FL_OK;
  }
  if (R == RKG_DISP_MPO_CL_REJ_POWER) {
    *Field = RKG_DISP_MPO_WF_POWER;
    *Value = (int32_t)Plan->C.Power;
  } else {
    (void)RkgDispCalcMpoWinRejectField(Over, RkgDispMpoClToWinResult(R), Field, Value);
  }
  return RKG_DISP_MPO_FL_WINPLAN;
}

// 一个叠加平面的写表（RkgDispMpoPlaneTable）接混合器四笔（窗口在本口首槽时没有）与 Cluster 窗口自己的混合级四笔，
// 从 F->W 的第 *Next 笔起排进去，*Next 往后推；结论写进 F 的 Ov* 字段与 OvPlan[Slot]。返回 RKG_DISP_MPO_FL_*（OK 或该
// 平面被拒的那一条），被拒时 Plane/Layer/Field/Value 说出是哪个平面、哪个字段、取值多少。
static uint32_t
RkgDispMpoFlipPlane (const RKG_DISP_MPO_FLIP_IN *In, uint32_t Slot, uint32_t *Next, RKG_DISP_MPO_FLIP *F)
{
  uint32_t                   N = *Next;
  const RKG_DISP_MPO_WIN_IN *Over = (Slot == 0u) ? &In->Over : &In->Over2;
  uint32_t                   Layer = (Slot == 0u) ? In->Layer : In->Layer2;
  uint32_t                   OverWin = (Slot == 0u) ? In->OverWin : In->Over2Win;
  uint32_t                   MixerOff = (Slot == 0u) ? In->OverMixerOff : In->Over2MixerOff;
  uint32_t                   Blend = (Slot == 0u) ? In->OverBlend : In->Over2Blend;
  uint32_t                   Mixers;
  uint32_t                   Kind;
  uint32_t                   Count;
  uint32_t                   Field;
  int32_t                    Value;
  const RKG_DISP_WIN_WRITE  *W;
  RKG_DISP_LAYER_WIN         Lw;
  uint32_t                   I;
  uint32_t                   R;

  F->OvLayer[Slot] = Layer;
  F->OvWin[Slot] = OverWin;
  if (Layer == 0u) {
    return RKG_DISP_MPO_FL_OK;                    // 这一层这次没提：清单里没有它的笔，写点把窗口关掉
  }
  F->OvPresent[Slot] = 1u;
  F->Plane = Slot + 1u;
  F->Layer = Layer;
  if (Layer != Slot + 1u) {
    return RkgDispMpoFlipReject(F, RKG_DISP_MPO_FL_LAYER, RKG_DISP_MPO_WF_NONE, (int32_t)Layer);
  }
  // 窗口编号 0 就是 CLUSTER0：判"有窗口没有"看它是不是窗口表里的一项，不看编号是不是 0。
  if (Over->Window != OverWin || RkgDispCalcLayerWindow(OverWin, &Lw) == 0u) {
    return RkgDispMpoFlipReject(F, RKG_DISP_MPO_FL_WINDOW, RKG_DISP_MPO_WF_WINDOW, (int32_t)OverWin);
  }
  R = RkgDispMpoPlaneTable(Over, In->SysStatus0, &F->OvPlan[Slot], &Kind, &Field, &Value);
  if (R != RKG_DISP_MPO_FL_OK) {
    return RkgDispMpoFlipReject(F, R, Field, Value);
  }
  // 写表是唯一的写入来源：结论里的笔按原样进清单。Esmart 的笔数按写表给的（RGB 12 笔、YUV 14 笔），不写死
  if (Kind == RKG_DISP_MPO_KIND_AFBC) {
    W = F->OvPlan[Slot].A.W;
    Count = RKG_DISP_MPO_CL_AFBC_WRITES;
    F->OvMst[Slot] = F->OvPlan[Slot].A.Mst;
  } else if (Kind == RKG_DISP_MPO_KIND_CL) {
    W = F->OvPlan[Slot].C.W;
    Count = RKG_DISP_MPO_CL_WRITES;
    F->OvMst[Slot] = F->OvPlan[Slot].C.Mst;
  } else {
    W = F->OvPlan[Slot].E.W;
    Count = F->OvPlan[Slot].E.Writes;
    F->OvMst[Slot] = F->OvPlan[Slot].E.Mst;
  }
  if (Count == 0u) {
    return RkgDispMpoFlipReject(F, RKG_DISP_MPO_FL_LAYER, RKG_DISP_MPO_WF_NONE, (int32_t)Layer);
  }
  if (N + Count > RKG_DISP_MPO_FLIP_WRITES) {
    return RkgDispMpoFlipReject(F, RKG_DISP_MPO_FL_FULL, RKG_DISP_MPO_WF_NONE, (int32_t)(N + Count));
  }
  for (I = 0; I < Count; I++) {
    F->W[N + I] = W[I];
  }
  F->OvIsCl[Slot] = (Kind != RKG_DISP_MPO_KIND_ESMART) ? 1u : 0u;
  F->OvAfbc[Slot] = (Kind == RKG_DISP_MPO_KIND_AFBC) ? 1u : 0u;
  N += Count;
  // 混合值只认 0（不透明）与 1（预乘 Alpha）。别的值在这里单判一条：交给下面的混合器写表会让原因落在
  // 混合器的偏移上，日志的字段写成 "unknown"、取值写成偏移，看不出是混合值不对。
  if (Blend > RKG_DISP_MPO_BLEND_ALPHA) {
    return RkgDispMpoFlipReject(F, RKG_DISP_MPO_FL_MIXER, RKG_DISP_MPO_WF_BLEND, (int32_t)Blend);
  }
  // 混合器四笔：叠加窗口在本口首槽（MixerOff = 0）时不经混合器，笔数为 0 且不算失败。混合器与下面的 Cluster 混合级
  // 两个写表函数只核给它们的上限（四笔），不知道清单里已经排了多少笔，所以余量在这里先核。
  if (MixerOff != 0u && N + RKG_DISP_MPO_MIX_COUNT > RKG_DISP_MPO_FLIP_WRITES) {
    return RkgDispMpoFlipReject(F, RKG_DISP_MPO_FL_FULL, RKG_DISP_MPO_WF_NONE, (int32_t)(N + RKG_DISP_MPO_MIX_COUNT));
  }
  Mixers = RkgDispCalcMpoMixerWrites(MixerOff, Blend, &F->W[N], RKG_DISP_MPO_MIX_COUNT);
  if (Mixers == 0u && MixerOff != 0u) {
    return RkgDispMpoFlipReject(F, RKG_DISP_MPO_FL_MIXER, RKG_DISP_MPO_WF_NONE, (int32_t)MixerOff);
  }
  N += Mixers;
  // Cluster 窗口自己的混合级：Linux 每次提交都给 Cluster 窗口写（vop2_setup_cluster_alpha），这里随写表每帧写。
  if (Kind != RKG_DISP_MPO_KIND_ESMART) {
    if (N + RKG_DISP_MPO_MIX_COUNT > RKG_DISP_MPO_FLIP_WRITES) {
      return RkgDispMpoFlipReject(F, RKG_DISP_MPO_FL_FULL, RKG_DISP_MPO_WF_NONE,
                                  (int32_t)(N + RKG_DISP_MPO_MIX_COUNT));
    }
    N += RkgDispCalcMpoClusterMixWrites(OverWin, &F->W[N], RKG_DISP_MPO_MIX_COUNT);
  }
  *Next = N;
  return RKG_DISP_MPO_FL_OK;
}

uint32_t
RkgDispCalcMpoFlipTable (const RKG_DISP_MPO_FLIP_IN *In, RKG_DISP_MPO_FLIP *Out)
{
  RKG_DISP_MPO_FLIP  F;
  RKG_DISP_LAYER_WIN Desk;
  RKG_DISP_LAYER_WIN Over1;
  RKG_DISP_LAYER_WIN Over2;
  uint32_t           DeskMstOff;
  uint32_t           CtrlOff;
  uint32_t           N;
  uint32_t           Slot;
  uint32_t           R;

  if (Out == NULL) {
    return RKG_DISP_MPO_FL_PARAM;
  }
  *Out = RkgDispMpoZeroFlip;
  if (In == NULL) {
    Out->Result = RKG_DISP_MPO_FL_PARAM;
    return Out->Result;
  }
  F = RkgDispMpoZeroFlip;
  F.Port = In->Port;
  F.DeskWin = In->DeskWin;
  F.Plane = 1u;                                   // 被拒的默认是层 1 的叠加平面（层 0 走翻页本体的核对）
  // 这次没有要写也没有要关的叠加层：只换桌面的翻页不走本表。只换叠加平面（没提层 0）的翻页走本表，
  // 平面数可以是 1（WDK：一次翻页只提要换的平面）。
  if ((In->Layer == 0u && In->Layer2 == 0u && In->CloseMask == 0u && In->CloseOn == 0u) || In->Planes == 0u) {
    *Out = F;
    return RkgDispMpoFlipReject(Out, RKG_DISP_MPO_FL_NO_PLANE, RKG_DISP_MPO_WF_NONE, (int32_t)In->Planes);
  }
  // 放行的平面数由开关与池给（RkgDispCalcMpoLimits）：开关 0 与探测档是 1，池只有一个平面时也是 1。
  if (In->MaxPlanes < In->Planes) {
    *Out = F;
    return RkgDispMpoFlipReject(Out, RKG_DISP_MPO_FL_COUNT, RKG_DISP_MPO_WF_NONE, (int32_t)In->Planes);
  }
  // 池要有叠加窗口；开着的那一层要分到窗口。只关窗口的一笔（这一帧没有层落在任何叠加窗口上）不需要窗口。
  if (In->PoolPlanes < 2u) {
    *Out = F;
    return RkgDispMpoFlipReject(Out, RKG_DISP_MPO_FL_WINDOW, RKG_DISP_MPO_WF_WINDOW, (int32_t)In->OverWin);
  }
  // 开着的那一层要分到窗口。编号 0 就是 CLUSTER0，判"分到窗口没有"看它是不是窗口表里的一项，不看编号是不是 0。
  if (In->Layer != 0u && RkgDispCalcLayerWindow(In->OverWin, &Over1) == 0u) {
    F.Plane = 1u;
    *Out = F;
    return RkgDispMpoFlipReject(Out, RKG_DISP_MPO_FL_WINDOW, RKG_DISP_MPO_WF_WINDOW, (int32_t)In->OverWin);
  }
  if (In->Layer2 != 0u && (In->PoolPlanes < 3u || RkgDispCalcLayerWindow(In->Over2Win, &Over2) == 0u)) {
    F.Plane = 2u;
    *Out = F;
    return RkgDispMpoFlipReject(Out, RKG_DISP_MPO_FL_WINDOW, RKG_DISP_MPO_WF_WINDOW, (int32_t)In->Over2Win);
  }
  // 桌面那一笔：与翻页本体的桌面写点写同一个寄存器、同一个值。MST 的块内偏移按桌面窗口的类别取
  // （Esmart 在 +0x14，DeskCluster 换的 CLUSTER1/CLUSTER2 在 +0x10）。
  if (RkgDispCalcLayerWindow(In->DeskWin, &Desk) == 0u ||
      RkgDispCalcMpoWinRegs(In->DeskWin, &DeskMstOff, &CtrlOff) == 0u) {
    *Out = F;
    return RkgDispMpoFlipReject(Out, RKG_DISP_MPO_FL_WINDOW, RKG_DISP_MPO_WF_WINDOW, (int32_t)In->DeskWin);
  }
  // 这次不换桌面（DeskPa 为 0）时第 0 笔留空：写点从第 1 笔写起，桌面地址归翻页本体，这里只为单测逐笔核对。
  if (In->DeskPa != 0u) {
    F.Desk = 1u;
    F.W[0].Off = Desk.Offset + DeskMstOff;
    F.W[0].Mask = RKG_DISP_LAYER_ANY;
    F.W[0].Val = (uint32_t)(In->DeskPa & 0xFFFFFFFFu);
  }
  // 提了而关着的层：写点关它的窗口。同一层既要写又要关说不清，按层号拒（调用方的归位已经排除这种组合）。
  for (Slot = 0u; Slot < RKG_DISP_MPO_FLIP_OVERLAYS; Slot++) {
    if ((In->CloseMask & (1u << Slot)) == 0u) {
      continue;
    }
    if (((Slot == 0u) ? In->Layer : In->Layer2) != 0u) {
      F.Plane = Slot + 1u;
      F.Layer = Slot + 1u;
      *Out = F;
      return RkgDispMpoFlipReject(Out, RKG_DISP_MPO_FL_LAYER, RKG_DISP_MPO_WF_NONE, (int32_t)(Slot + 1u));
    }
    F.OvClose[Slot] = 1u;
  }
  // 这次要关的窗口（按窗口，不按层）：排在各个平面之前，硬件看到的次序是先关窗再写各层。分派保证同一个窗口不会
  // 既写又关（关掉的窗口上不落层），表函数再核一次：同一笔里既写又关说不清以哪个为准，按层号拒。
  N = 1u;
  for (Slot = 0u; Slot < RKG_DISP_MPO_FLIP_OVERLAYS; Slot++) {
    if ((In->CloseOn & (1u << Slot)) == 0u) {
      continue;
    }
    if ((In->Layer != 0u && In->CloseWin[Slot] == In->OverWin) ||
        (In->Layer2 != 0u && In->CloseWin[Slot] == In->Over2Win)) {
      F.Layer = Slot + 1u;
      *Out = F;
      return RkgDispMpoFlipReject(Out, RKG_DISP_MPO_FL_LAYER, RKG_DISP_MPO_WF_WINDOW, (int32_t)In->CloseWin[Slot]);
    }
    if (RkgDispCalcMpoWinIsCluster(In->CloseWin[Slot]) != 0u) {
      R = RkgDispCalcMpoClusterCloseWrites(In->CloseWin[Slot], &F.W[N], 2u);
    } else {
      R = RkgDispCalcMpoWinCloseWrites(In->CloseWin[Slot], &F.W[N], 2u);
    }
    if (R == 0u || N + R > RKG_DISP_MPO_FLIP_WRITES) {
      F.Layer = Slot + 1u;
      *Out = F;
      return RkgDispMpoFlipReject(Out, RKG_DISP_MPO_FL_WINDOW, RKG_DISP_MPO_WF_WINDOW, (int32_t)In->CloseWin[Slot]);
    }
    F.CloseWin[Slot] = In->CloseWin[Slot];
    F.CloseOn |= 1u << Slot;
    N += R;
  }
  // 层 1、层 2 两个叠加平面各排一张写表；任一平面被拒就整次拒绝（写清单作废，一个寄存器都不写）。
  for (Slot = 0u; Slot < RKG_DISP_MPO_FLIP_OVERLAYS; Slot++) {
    R = RkgDispMpoFlipPlane(In, Slot, &N, &F);
    if (R != RKG_DISP_MPO_FL_OK) {
      *Out = F;
      return R;
    }
  }
  // 桌面窗口的混合器排在最后：层 0 在叠加窗口之上，按 RkgDispCalcMpoDeskBlend 的结论写预乘 Alpha 或不透明，与各层
  // 同一笔 CFG_DONE 生效。桌面在本口首槽时（层序没写定）不经混合器，一笔不写。
  if (In->DeskBlend > RKG_DISP_MPO_DESK_HIDDEN) {
    F.Plane = 0u;
    F.Layer = 0u;
    *Out = F;
    return RkgDispMpoFlipReject(Out, RKG_DISP_MPO_FL_MIXER, RKG_DISP_MPO_WF_BLEND, (int32_t)In->DeskBlend);
  }
  if (In->DeskMixerOff != 0u) {
    if (N + RKG_DISP_MPO_MIX_COUNT > RKG_DISP_MPO_FLIP_WRITES) {
      F.Plane = 0u;
      F.Layer = 0u;
      *Out = F;
      return RkgDispMpoFlipReject(Out, RKG_DISP_MPO_FL_FULL, RKG_DISP_MPO_WF_NONE,
                                  (int32_t)(N + RKG_DISP_MPO_MIX_COUNT));
    }
    R = RkgDispCalcMpoMixerWrites(In->DeskMixerOff, In->DeskBlend, &F.W[N], RKG_DISP_MPO_MIX_COUNT);
    if (R == 0u) {
      F.Plane = 0u;
      F.Layer = 0u;
      *Out = F;
      return RkgDispMpoFlipReject(Out, RKG_DISP_MPO_FL_MIXER, RKG_DISP_MPO_WF_NONE, (int32_t)In->DeskMixerOff);
    }
    N += R;
  }
  F.Count = N;
  F.Result = RKG_DISP_MPO_FL_OK;
  *Out = F;
  return F.Result;
}

// 只提层 0（不提叠加层）的翻页在本口有开着的叠加层时的写清单：桌面窗口的混合器四笔排在第 1～4 笔，第 0 笔留位
// （桌面地址归翻页本体写），与桌面地址同一笔 CFG_DONE 生效，与列出叠加层的翻页同一个写点。Port 是本口，
// DeskMixerOff 是池的桌面混合器偏移（本口首槽为 0，不经混合器），DeskBlend 是 RkgDispCalcMpoDeskBlend 的结论。
// 回笔数：排出来是 1 + 4 笔。DeskMixerOff 为 0、DeskBlend 不是三种取值之一、偏移不在混合器那一组（判据同
// RkgDispCalcMpoMixerWrites）或 Port 越界时返回 0，Out 是空清单（Port = RKG_DISP_PORT_COUNT，一笔都不写）。
// Layer 记 0：这一张清单只有层 0，写点据它不把这一笔当成关窗口的清单（RKG_DISP_MPO_LAYER_NONE 只给关窗口用）。
uint32_t
RkgDispCalcMpoDeskOnlyTable (uint32_t Port, uint32_t DeskMixerOff, uint32_t DeskBlend, RKG_DISP_MPO_FLIP *Out)
{
  RKG_DISP_MPO_FLIP F;
  uint32_t          N;

  if (Out == NULL) {
    return 0u;
  }
  *Out = RkgDispMpoZeroFlip;
  Out->Port = RKG_DISP_PORT_COUNT;
  if (Port >= RKG_DISP_PORT_COUNT || DeskMixerOff == 0u || DeskBlend > RKG_DISP_MPO_DESK_HIDDEN) {
    return 0u;
  }
  F = RkgDispMpoZeroFlip;
  F.Port = Port;
  F.Layer = 0u;
  F.Result = RKG_DISP_MPO_FL_OK;
  N = RkgDispCalcMpoMixerWrites(DeskMixerOff, DeskBlend, &F.W[1], RKG_DISP_MPO_MIX_COUNT);
  if (N == 0u) {
    return 0u;
  }
  F.Count = 1u + N;
  *Out = F;
  return F.Count;
}

const char *
RkgDispCalcMpoFlipName (uint32_t Result)
{
  switch (Result) {
    case RKG_DISP_MPO_FL_OK:
      return "ok";
    case RKG_DISP_MPO_FL_PARAM:
      return "bad parameter";
    case RKG_DISP_MPO_FL_NO_PLANE:
      return "no overlay layer to write or close";
    case RKG_DISP_MPO_FL_COUNT:
      return "more planes than this port allows";
    case RKG_DISP_MPO_FL_WINDOW:
      return "the pool gives no overlay window for this layer";
    case RKG_DISP_MPO_FL_LAYER:
      return "the layer index is beyond what this port allows or used twice";
    case RKG_DISP_MPO_FL_PROBE:
      return RKG_DISP_MPO_PROBE_REASON;
    case RKG_DISP_MPO_FL_PORT:
      return "the port cannot take this flip";
    case RKG_DISP_MPO_FL_WINPLAN:
      return "the overlay window write table rejected the plane";
    case RKG_DISP_MPO_FL_MIXER:
      return "the overlay mixer offset is not one of the seven mixers";
    // 下面七条与上面的探测档、口两条由驱动在排表之前就判出来（池、平面字段、分配记录、段地址、开关与口）：日志行用的是
    // 同一个函数，少一条就会写成 "reason unknown"，等于不写原因。
    case RKG_DISP_MPO_FL_SOURCE:
      return "the source id is out of range";
    case RKG_DISP_MPO_FL_CONTEXT:
      return "the plane has no context data with a segment address";
    case RKG_DISP_MPO_FL_DISABLED:
      return "the overlay plane is not enabled";
    case RKG_DISP_MPO_FL_SWITCH:
      return "an overlay plane in a mode switch (context count 0)";
    case RKG_DISP_MPO_FL_RECORD:
      return "the overlay allocation record is missing or empty";
    case RKG_DISP_MPO_FL_RANGE:
      return "the overlay plane segment address has no usable pa";
    case RKG_DISP_MPO_FL_AFBC:
      return "an AFBC plane cannot be scanned on an Esmart window";
    case RKG_DISP_MPO_FL_FULL:
      return "the overlay write list has no room for these writes";
    default:
      return "unknown";
  }
}

// =====================================================================================================================
// 关平面与平面数变化（关窗的笔数按窗口类别）
// =====================================================================================================================
// 关窗口的笔数按类别（Esmart 两笔：REGION0_CTRL 清 WIN_EN 与 UV 交换、CTRL0 清 Y2R；Cluster 两笔清 WIN_CTRL0 与 CLUSTER_CTRL 的使能位），清单里第 0 笔
// 留位给桌面地址：翻页本体按多平面清单的同一套写点写第 1 笔起，第 0 笔由翻页本体的桌面写点写它自己的值。
// 窗口已经关着时一笔都不排：不用的窗口不必再提交一次，也就不会为它多发一笔 CFG_DONE。
// 判"开着没有"用窗口的使能位（两个类别的使能位都在块内 +0x00/+0x10 那个寄存器的 bit0，见 RkgDispCalcMpoWinRegs）。
// 窗口所属的口取自调用方（In->Port）并照原样写进清单：写点按清单的 Port 判本口，写错口一笔都不写。
uint32_t
RkgDispCalcMpoCloseTable (const RKG_DISP_MPO_CLOSE_IN *In, RKG_DISP_MPO_FLIP *Out)
{
  RKG_DISP_MPO_FLIP F;
  uint32_t          N;

  if (Out == NULL) {
    return 0u;
  }
  *Out = RkgDispMpoZeroFlip;
  if (In == NULL) {
    return 0u;
  }
  F = RkgDispMpoZeroFlip;
  F.Layer = RKG_DISP_MPO_LAYER_NONE;               // 没有平面：写点据此不记待确认的编号与地址
  F.Port = In->Port;
  if (In->OverOn == 0u || (In->Ctrl & RKG_DISP_LAYER_WIN_EN) == 0u) {
    *Out = F;                                      // 没有叠加窗口（看 OverOn，不看编号是不是 0），或者它已经关着：不算失败
    return 0u;
  }
  // 关窗的笔数按窗口类别：Esmart 两笔（REGION0_CTRL 清 WIN_EN 与 UV 交换、CTRL0 清 Y2R）；Cluster 两笔（WIN_CTRL0 与 CLUSTER_CTRL）。
  if (RkgDispCalcMpoWinIsCluster(In->OverWin) != 0u) {
    N = RkgDispCalcMpoClusterCloseWrites(In->OverWin, &F.W[1], RKG_DISP_MPO_FLIP_WRITES - 1u);
  } else {
    N = RkgDispCalcMpoWinCloseWrites(In->OverWin, &F.W[1], RKG_DISP_MPO_FLIP_WRITES - 1u);
  }
  if (N == 0u) {
    *Out = F;                                      // 不是池认识的窗口：没有可写的，调用方不记拒绝
    return 0u;
  }
  F.Result = RKG_DISP_MPO_FL_OK;
  F.CloseWin[0] = In->OverWin;                    // 编号可以是 CLUSTER0
  F.CloseOn = 1u;
  F.Count = 1u + N;
  *Out = F;
  return F.Count;
}

static const RKG_DISP_MPO_RESET RkgDispMpoZeroReset = { 0u };   // 全 0 的清单（纯函数文件不用 memset）

// 复位时关全部叠加窗口的写清单（规则见 dispout_mpo.h）。关窗的笔借用 RkgDispCalcMpoCloseTable（第 0 笔留位不取），
// 每口关过窗口才加一笔本口的 CFG_DONE。
uint32_t
RkgDispCalcMpoResetWrites (const RKG_DISP_MPO_RESET_IN *In, RKG_DISP_MPO_RESET *Out)
{
  RKG_DISP_MPO_CLOSE_IN Ci;
  RKG_DISP_MPO_FLIP     T;
  uint32_t              Port;
  uint32_t              Slot;
  uint32_t              WinNo;
  uint32_t              Before;
  uint32_t              Seen;
  uint32_t              p;
  uint32_t              s;
  uint32_t              i;

  if (Out == NULL) {
    return 0u;
  }
  *Out = RkgDispMpoZeroReset;
  if (In == NULL) {
    return 0u;
  }
  for (Port = 0u; Port < RKG_DISP_PORT_COUNT; Port++) {
    Before = Out->Count;
    for (Slot = 0u; Slot < RKG_DISP_MPO_RESET_CAND; Slot++) {
      WinNo = In->Win[Port][Slot];
      if ((In->WinOn[Port] & (1u << Slot)) == 0u) {
        continue;                                  // 这一格没有窗口（编号 0 是 CLUSTER0，不能按编号判）
      }
      // 前面出现过的同一个窗口（前面各口的全部格、本口前面的格）：已经按第一次出现的那一格处理过
      Seen = 0u;
      for (p = 0u; p <= Port && Seen == 0u; p++) {
        for (s = 0u; s < ((p == Port) ? Slot : RKG_DISP_MPO_RESET_CAND); s++) {
          if ((In->WinOn[p] & (1u << s)) != 0u && In->Win[p][s] == WinNo) {
            Seen = 1u;
            break;
          }
        }
      }
      if (Seen != 0u) {
        continue;
      }
      // 任一口当前的桌面窗口：永远不关（哪一口有桌面窗口的记录看 DeskOn，不看 DeskWin 是不是 0）
      for (p = 0u; p < RKG_DISP_PORT_COUNT; p++) {
        if ((In->DeskOn & RKG_DISP_PORT_BIT(p)) != 0u && In->DeskWin[p] == WinNo) {
          Seen = 1u;
        }
      }
      if (Seen != 0u) {
        Out->DeskSkip++;
        continue;
      }
      Ci.OverWin = WinNo;
      Ci.OverOn = 1u;
      Ci.Port = Port;
      Ci.Ctrl = In->Ctrl[Port][Slot];
      if (RkgDispCalcMpoCloseTable(&Ci, &T) == 0u) {
        continue;                                  // 已经关着，或不是池认识的窗口
      }
      for (i = 1u; i < T.Count && Out->Count < RKG_DISP_MPO_RESET_WRITES; i++) {
        Out->W[Out->Count++] = T.W[i];
      }
      Out->Closed[Port][Slot] = WinNo;
      Out->ClosedOn[Port] |= 1u << Slot;
    }
    // 本口关过窗口：桌面的混合器写回不透明，与关窗同一笔 CFG_DONE（叠加层全关之后桌面之下只剩背景）
    if (Out->Count != Before && In->DeskMixOff[Port] != 0u &&
        Out->Count + RKG_DISP_MPO_MIX_COUNT < RKG_DISP_MPO_RESET_WRITES) {
      Out->Count += RkgDispCalcMpoMixerWrites(In->DeskMixOff[Port], 0u, &Out->W[Out->Count], RKG_DISP_MPO_MIX_COUNT);
    }
    if (Out->Count != Before && Out->Count < RKG_DISP_MPO_RESET_WRITES) {
      Out->W[Out->Count].Off = RKG_DISP_VOP2_CFG_DONE;
      Out->W[Out->Count].Mask = RKG_DISP_LAYER_ANY;
      Out->W[Out->Count].Val = RkgDispPortHw[Port].CfgDone;
      Out->Count++;
      Out->PortMask |= RKG_DISP_PORT_BIT(Port);
    }
  }
  return Out->Count;
}

// 一帧提交放行的平面数。档与池的关系照 RkgDispCalcMpoLimits，唯一的差别是池给 0 个平面时仍放行一个：
// 那一档能力报 0 个平面，可桌面那一层照样要换帧，按 0 个放行会把每一次翻页都拒掉。
// 探测档的"只放行单平面"单独回一个码，调用方把原因写成 "probe mode"（与核对那一路同一个原因）。
uint32_t
RkgDispCalcMpoPlaneAllow (const RKG_DISP_MPO_ALLOW_IN *In, uint32_t *Allowed)
{
  uint32_t Mode;
  uint32_t Max = 1u;
  uint32_t R = RKG_DISP_MPO_ALLOW_OK;

  if (In == NULL) {
    if (Allowed != NULL) {
      *Allowed = 0u;
    }
    return RKG_DISP_MPO_ALLOW_PARAM;
  }
  Mode = RkgDispCalcMpoMode(In->Mode);             // 收归一值与开关原值，两者都幂等
  if (Mode == RKG_DISP_MPO_MODE_POOL && In->PoolPlanes > 1u) {
    Max = In->PoolPlanes;
  }
  if (In->Planes > Max) {
    R = (Mode == RKG_DISP_MPO_MODE_PROBE) ? RKG_DISP_MPO_ALLOW_PROBE : RKG_DISP_MPO_ALLOW_COUNT;
  }
  if (Allowed != NULL) {
    *Allowed = Max;
  }
  return R;
}

const char *
RkgDispCalcMpoAllowName (uint32_t Result)
{
  switch (Result) {
    case RKG_DISP_MPO_ALLOW_OK:
      return "ok";
    case RKG_DISP_MPO_ALLOW_PROBE:
      return RKG_DISP_MPO_PROBE_REASON;
    case RKG_DISP_MPO_ALLOW_COUNT:
      return "more planes than this port allows";
    case RKG_DISP_MPO_ALLOW_PARAM:
      return "bad parameter";
    default:
      return "unknown";
  }
}

// =====================================================================================================================
// 多平面完成上报
// =====================================================================================================================
// 一笔提交的记账（规则见 dispout_mpo.h）。层 0 不记关掉：它关着时只是没有地址，编号照报。
void
RkgDispCalcMpoSetPut (RKG_DISP_MPO_SET *Set, uint32_t Layer, uint64_t Id, uint64_t Mst, uint32_t Closed)
{
  uint32_t Bit;

  if (Set == NULL || Layer >= RKG_DISP_MPO_MAX_PLANES) {
    return;
  }
  Bit = 1u << Layer;
  Set->Layers |= Bit;
  Set->Id[Layer] = Id;
  if (Closed != 0u && Layer != 0u) {
    Set->Closed |= Bit;
    Set->Mst[Layer] = 0u;
  } else {
    Set->Closed &= ~Bit;
    Set->Mst[Layer] = Mst;
  }
}

uint32_t
RkgDispCalcMpoSetOverwrite (const RKG_DISP_MPO_SET *Set, uint32_t Layer, uint64_t Id, uint64_t *Old)
{
  if (Old != NULL) {
    *Old = 0u;
  }
  if (Set == NULL || Layer >= RKG_DISP_MPO_MAX_PLANES || Id == 0u || (Set->Layers & (1u << Layer)) == 0u ||
      Set->Id[Layer] == 0u || Set->Id[Layer] == Id) {
    return 0u;
  }
  if (Old != NULL) {
    *Old = Set->Id[Layer];
  }
  return 1u;
}

// 先去掉上一笔关掉、这一笔没再提的叠加层，再把这一笔提到的层盖进去；关掉而没有编号的层没有可报的东西，同样去掉。
void
RkgDispCalcMpoSetLatch (const RKG_DISP_MPO_SET *Pend, RKG_DISP_MPO_SET *Scan)
{
  uint32_t Layer;
  uint32_t Bit;

  if (Pend == NULL || Scan == NULL) {
    return;
  }
  for (Layer = 1u; Layer < RKG_DISP_MPO_MAX_PLANES; Layer++) {
    Bit = 1u << Layer;
    if ((Scan->Closed & Bit) != 0u && (Pend->Layers & Bit) == 0u) {
      Scan->Id[Layer] = 0u;
      Scan->Mst[Layer] = 0u;
      Scan->Closed &= ~Bit;
    }
  }
  for (Layer = 0u; Layer < RKG_DISP_MPO_MAX_PLANES; Layer++) {
    Bit = 1u << Layer;
    if ((Pend->Layers & Bit) == 0u) {
      continue;
    }
    Scan->Id[Layer] = Pend->Id[Layer];
    Scan->Mst[Layer] = Pend->Mst[Layer];
    Scan->Closed = (Scan->Closed & ~Bit) | (Pend->Closed & Bit);
    if ((Scan->Closed & Bit) != 0u && Scan->Id[Layer] == 0u) {
      Scan->Closed &= ~Bit;
    }
  }
}

uint32_t
RkgDispCalcMpoSetOpen (const RKG_DISP_MPO_SET *Pend, const RKG_DISP_MPO_SET *Scan)
{
  uint32_t Bits = 0u;
  uint32_t Layer;
  uint32_t Bit;

  if (Pend == NULL || Scan == NULL) {
    return 0u;
  }
  for (Layer = 1u; Layer < RKG_DISP_MPO_MAX_PLANES; Layer++) {
    Bit = 1u << Layer;
    if ((Pend->Layers & Bit) != 0u) {
      if ((Pend->Closed & Bit) == 0u) {
        Bits |= 1u << (Layer - 1u);
      }
    } else if ((Scan->Closed & Bit) == 0u && (Scan->Id[Layer] != 0u || Scan->Mst[Layer] != 0u)) {
      Bits |= 1u << (Layer - 1u);
    }
  }
  return Bits;
}

// 判序：没在等 → 已报过 → 写过 → 还没记上时刻或钟倒退 → 不到 500 ms → 离本源上一行不到 1 秒。
uint32_t
RkgDispCalcMpoWaitLate (const RKG_DISP_MPO_WAIT_IN *In, uint32_t *WaitMs)
{
  uint64_t Ms;

  if (WaitMs != NULL) {
    *WaitMs = 0u;
  }
  if (In == NULL || In->AccId == 0u || In->AccId == In->DoneId || In->AccId == In->WarnedId) {
    return 0u;
  }
  if (In->AccT == 0u || In->Now < In->AccT) {
    return 0u;
  }
  Ms = (In->Now - In->AccT) / 10000u;
  if (WaitMs != NULL) {
    *WaitMs = (Ms > 0xFFFFFFFFu) ? 0xFFFFFFFFu : (uint32_t)Ms;
  }
  if (Ms < RKG_DISP_MPO_WAIT_WARN_MS) {
    return 0u;
  }
  if (In->LastLogT != 0u && In->Now >= In->LastLogT &&
      (In->Now - In->LastLogT) / 10000u < RKG_DISP_MPO_WAIT_GAP_MS) {
    return 0u;
  }
  return 1u;
}

// 一张通知的平面项。每个已扫编号非 0 的层一项，按层号从小到大排；项数与层号都不越过适配器报的 MaxOverlayPlanes
// （系统按它开比对用的格子，越界的项会被丢掉，层号错位的项会去比别人的编号）。
uint32_t
RkgDispCalcMpoVsyncPlanes (const RKG_DISP_MPO_VSYNC_IN *In, RKG_DISP_MPO_VSYNC_ITEM *Out, uint32_t Max)
{
  uint32_t Limit;
  uint32_t Layer;
  uint32_t N = 0u;

  if (In == NULL || Out == NULL || Max == 0u || In->CapsOn == 0u) {
    return 0u;                                     // 没报多平面叠加：调用方照旧按地址报
  }
  Limit = (Max < In->MaxPlanes) ? Max : In->MaxPlanes;
  if (Limit > RKG_DISP_MPO_MAX_PLANES) {
    Limit = RKG_DISP_MPO_MAX_PLANES;
  }
  for (Layer = 0u; Layer < Limit; Layer++) {
    if (In->Id[Layer] == 0u) {
      continue;                                    // 这一层没开：不占一项
    }
    Out[N].Layer = Layer;
    Out[N].PresentId = In->Id[Layer];
    N++;
  }
  return N;
}

// =====================================================================================================================
// Cluster 窗口的写表（线性）
// =====================================================================================================================
// 13 笔的口径见 dispout_mpo.h。要点：
//   1. 本表接四个 Cluster 窗口（CLUSTER0～3）：CLUSTER0 归 VP0，目标 2（DP）的桌面窗口用它；
//      叠加池仍只认 CLUSTER1～3（池的布局表里没有 CLUSTER0）；
//   2. 块内偏移与 Esmart 不同（MST 在 +0x10、VIR 在 +0x18，读通道号在 CTRL2，总线号在 CLUSTER_CTRL bit13）；
//   3. 缩放只写亮度一组（SCL_FACTOR_YRGB 与 WIN_CTRL1 的两个模式位），主线对 Cluster 跳过滤波与色度的设置；
//   4. 目标矩形整个要在屏内：这张表是给桌面窗口的，不做 Esmart 叠加平面那套屏外裁剪；
//   5. 打开前先核对电源位，有一位不是 0 就不开并给出是哪一位，驱动不写 SYS_PD_CTRL；
//   6. AFBCD_CTRL 的 bit7（行缓冲半块）线性也要写 1：主线在 AFBC 分支之前对 Cluster 窗口无条件写它，
//      厂商内核的注释写明 RK3588 的线与块模式都要 1。停在复位值 0 时每 16 行只有前 8 行有内容
//      （主线 vop2_plane_atomic_update、vop2_half_block_enable；厂商内核的注释
//      "rk3588 should set half_block_en to 1 in line and tile mode"）[DSP-MPO-AFBC]。
// 窗口延迟不写：开发板实测 0x6F0、0x6F4 都读回 0x04040404，每窗一字节已经是 4（Linux 要写的值）；
// 每窗一字节的布局未在开发板上确认，写错会改动别的窗口的延迟，因此不写这几个寄存器。
static const RKG_DISP_MPO_CL_PLAN RkgDispMpoZeroClPlan = { 0u };

// 四个 Cluster 的总线（Linux 给 RK3588 的分配；开发板实测的 ESMART 读数印证了同一张表的位域）
// [EXT-VOP]。CLUSTER0 总线 0、2/3（父域，归 VP0）；CLUSTER1 总线 0、6/7；CLUSTER2 总线 1、2/3；
// CLUSTER3 总线 1、6/7。
typedef struct _RKG_DISP_MPO_CL_CHAN {
  uint32_t Win;
  uint32_t Bus;
} RKG_DISP_MPO_CL_CHAN;

#define RKG_DISP_MPO_CL_CHAN_COUNT 4u

static const RKG_DISP_MPO_CL_CHAN RkgDispMpoClChan[RKG_DISP_MPO_CL_CHAN_COUNT] = {
    { RKG_DISP_WIN_CLUSTER0, 0u },
    { RKG_DISP_WIN_CLUSTER1, 0u },
    { RKG_DISP_WIN_CLUSTER2, 1u },
    { RKG_DISP_WIN_CLUSTER3, 1u },
};

// 一个 Cluster 在 SYS_STATUS0 里的电源位与父域核对。返回 RKG_DISP_MPO_CL_PD_*。
// 窗口编号不连续（CLUSTER1=1、CLUSTER2=6、CLUSTER3=7），位号按 CLUSTER1→bit9、CLUSTER2→bit10、CLUSTER3→bit11 查表。
static uint32_t
RkgDispMpoClPdBit (uint32_t Win)
{
  switch (Win) {
    case RKG_DISP_WIN_CLUSTER1:
      return 9u;
    case RKG_DISP_WIN_CLUSTER2:
      return 10u;
    case RKG_DISP_WIN_CLUSTER3:
      return 11u;
    default:
      return 0u;                                     // CLUSTER0 的位号由调用方直接用父域位
  }
}

uint32_t
RkgDispCalcMpoClusterPower (uint32_t Win, uint32_t SysStatus0)
{
  uint32_t Bit;

  if (Win == RKG_DISP_WIN_CLUSTER0) {
    Bit = RKG_DISP_MPO_CL_PD_PARENT_BIT;             // CLUSTER0 是父域，只判自己
  } else if (RkgDispCalcMpoWinIsCluster(Win) != 0u) {
    if (((SysStatus0 >> RKG_DISP_MPO_CL_PD_PARENT_BIT) & 1u) != 0u) {
      return RKG_DISP_MPO_CL_PD_PARENT;              // 父域关着，先不开
    }
    Bit = RkgDispMpoClPdBit(Win);
  } else {
    return RKG_DISP_MPO_CL_PD_PARAM;
  }
  if (((SysStatus0 >> Bit) & 1u) != 0u) {
    return RKG_DISP_MPO_CL_PD_SELF;
  }
  return RKG_DISP_MPO_CL_PD_OK;
}

// 一个轴的缩放：口径与 Esmart 相同（12 位小数、1:1 写 0），上限换成 4 倍。倍率超出 1/4～4 返回 0。
static uint32_t
RkgDispMpoClScaleAxis (uint32_t Src, uint32_t Dst, uint32_t *Factor, uint32_t *Mode)
{
  if (Src == 0u || Dst == 0u) {
    return 0u;
  }
  if ((uint64_t)Src > (uint64_t)Dst * RKG_DISP_MPO_CL_SCALE_MAX ||
      (uint64_t)Dst > (uint64_t)Src * RKG_DISP_MPO_CL_SCALE_MAX) {
    return 0u;
  }
  // 因子照 vop2_scale_factor 的算式（RkgDispCalcScaleFactor，定义在 dispout_calc.c），
  // 与 Esmart 表同一套：放大 16 位小数、双线性缩小 12 位小数、逐次减 1 校准，1:1 写 0。
  *Mode = (Src == Dst) ? RKG_DISP_SCALE_MODE_NONE
                       : ((Src < Dst) ? RKG_DISP_SCALE_MODE_UP : RKG_DISP_SCALE_MODE_DOWN);
  *Factor = RkgDispCalcScaleFactor(*Mode, Src, Dst);
  return 1u;
}

// Cluster 写表（线性与 AFBC 两张，桌面与叠加窗口共用）WIN_CTRL1 那一笔的掩码：两个缩放模式位、横向放大的双三次
// 系数位 [3:2] 与两个竖向隔行取位 GT2（bit28）、GT4（bit29）每次都写，值取本次的缩放（不隔行取时两位写 0）与系数 0。
// 厂商内核每次更新窗口都按本次缩放写这两位
// [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:3741-3742、:3746-3747；主线同
// ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:605-606]，并把 `bic_coe_sel` 写 0
// [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:3759]。
// 只在隔行取时才盖这两位的话，读改写会把上一次隔行取写进的 1 留在寄存器里，窗口隔行取、画面只占上半屏（开发板实测：
// CLUSTER1 桌面一次缩小置了 GT2，之后 3840×2160 1:1 读回 0x10000000）；同一窗口之后换作叠加窗口同样会继承它。
// 系数位同理：不盖它时寄存器停在复位值或上一次留下的档位，画面按那一档系数插值。
#define RKG_DISP_MPO_CL_CTRL1_WRITE_MASK \
  (RKG_DISP_MPO_CL_CTRL1_MASK | RKG_DISP_MPO_CL_CTRL1_BIC_COE | RKG_DISP_MPO_CL_CTRL1_GT2 | \
   RKG_DISP_MPO_CL_CTRL1_GT4)

// 拒绝：清空输出并回原因码。
static uint32_t
RkgDispMpoClReject (RKG_DISP_MPO_CL_PLAN *Out, uint32_t Reason, uint32_t Power)
{
  *Out = RkgDispMpoZeroClPlan;
  Out->Result = Reason;
  Out->Power = Power;
  return Reason;
}

// 线性 Cluster 写表的唯一构造。On 非 0 时两笔使能笔（CLUSTER_CTRL 与 WIN_CTRL0 的 bit0）写 1，为 0 时同两笔写 0，
// 其余各笔都相同。
static uint32_t
RkgDispMpoClOpenTable (const RKG_DISP_MPO_CL_IN *In, uint32_t On, RKG_DISP_MPO_CL_PLAN *Out);

uint32_t
RkgDispCalcMpoClusterOpenWrites (const RKG_DISP_MPO_CL_IN *In, RKG_DISP_MPO_CL_PLAN *Out)
{
  return RkgDispMpoClOpenTable(In, 1u, Out);
}

// Cluster WIN_CTRL0 的 R2Y（bit9）与 CSC（[11:10]）一笔的掩码与值。叠加窗口（CscWrite = 1）按本口线路编码写：
// 非 RGB 置 R2Y 与 CSC，RGB 两者清 0；桌面窗口（CscWrite = 0）掩码为 0，不写这几位。
static void
RkgDispMpoClCscBits (uint32_t CscWrite, uint32_t Encoding, uint32_t Csc, uint32_t *Mask, uint32_t *Val)
{
  *Mask = 0u;
  *Val = 0u;
  if (CscWrite == 0u) {
    return;
  }
  *Mask = RKG_DISP_CL_CTRL0_R2Y | RKG_DISP_CL_CTRL0_CSC_MASK;
  if (Encoding != RKG_DISP_MPO_WIRE_RGB) {
    *Val = RKG_DISP_CL_CTRL0_R2Y | ((Csc << RKG_DISP_CL_CTRL0_CSC_SHIFT) & RKG_DISP_CL_CTRL0_CSC_MASK);
  }
}

static uint32_t
RkgDispMpoClOpenTable (const RKG_DISP_MPO_CL_IN *In, uint32_t On, RKG_DISP_MPO_CL_PLAN *Out)
{
  RKG_DISP_MPO_CL_PLAN P;
  RKG_DISP_LAYER_WIN   Win;
  uint32_t             Bus = 0u;
  uint32_t             Code;
  uint32_t             RbSwap;
  uint32_t             Fx;
  uint32_t             Fy;
  uint32_t             Mx;
  uint32_t             My;
  uint32_t             Sw;
  uint32_t             Sh;
  uint32_t             Dw;
  uint32_t             Dh;
  uint32_t             ShAdj;
  uint32_t             SkipBits;
  uint32_t             Power;
  uint32_t             CscMask;
  uint32_t             CscVal;
  uint64_t             Mst;
  uint32_t             I;

  if (Out == NULL) {
    return RKG_DISP_MPO_CL_REJ_PARAM;
  }
  *Out = RkgDispMpoZeroClPlan;
  if (In == NULL) {
    return RkgDispMpoClReject(Out, RKG_DISP_MPO_CL_REJ_PARAM, RKG_DISP_MPO_CL_PD_OK);
  }
  if (RkgDispCalcMpoWinIsCluster(In->Window) == 0u || RkgDispCalcLayerWindow(In->Window, &Win) == 0u) {
    return RkgDispMpoClReject(Out, RKG_DISP_MPO_CL_REJ_WINDOW, RKG_DISP_MPO_CL_PD_OK);
  }
  if (RkgDispMpoWinFormat(In->Format, &Code, &RbSwap) == 0u) {
    return RkgDispMpoClReject(Out, RKG_DISP_MPO_CL_REJ_FORMAT, RKG_DISP_MPO_CL_PD_OK);
  }
  // 电源：有一位不是 0 就不开，写清是父域还是本域；同一个原因只写第一次由调用方记
  Power = RkgDispCalcMpoClusterPower(In->Window, In->SysStatus0);
  if (Power != RKG_DISP_MPO_CL_PD_OK) {
    return RkgDispMpoClReject(Out, RKG_DISP_MPO_CL_REJ_POWER, Power);
  }
  // 读通道号：有效值 0x1～0xE，同一个窗口的两个号不能相同
  if (In->YrgbId == 0u || In->YrgbId > RKG_DISP_MPO_WIN_ID_MAX || In->UvId == 0u ||
      In->UvId > RKG_DISP_MPO_WIN_ID_MAX || In->YrgbId == In->UvId) {
    return RkgDispMpoClReject(Out, RKG_DISP_MPO_CL_REJ_IDS, Power);
  }
  // 源矩形：左上非负、宽高为正，不超过 4096×4320。起点不是 0 时扫描地址按它后移（与 Esmart 表同一算式）
  if (In->SrcLeft < 0 || In->SrcTop < 0 || In->SrcRight <= In->SrcLeft || In->SrcBottom <= In->SrcTop ||
      In->ScreenW == 0u || In->ScreenH == 0u) {
    return RkgDispMpoClReject(Out, RKG_DISP_MPO_CL_REJ_RECT, Power);
  }
  Sw = (uint32_t)(In->SrcRight - In->SrcLeft);
  Sh = (uint32_t)(In->SrcBottom - In->SrcTop);
  if (Sw > RKG_DISP_MPO_WIN_MAX_W || Sh > RKG_DISP_MPO_WIN_MAX_H) {
    return RkgDispMpoClReject(Out, RKG_DISP_MPO_CL_REJ_RECT, Power);
  }
  // 给了分配宽高时源矩形必须在分配之内（叠加平面）；桌面窗口传 0，整幅扫
  if ((In->BufW != 0u || In->BufH != 0u) &&
      ((uint32_t)In->SrcRight > In->BufW || (uint32_t)In->SrcBottom > In->BufH)) {
    return RkgDispMpoClReject(Out, RKG_DISP_MPO_CL_REJ_LAYOUT, Power);
  }
  // 目标矩形：非负、宽高为正、整个在屏内
  if (In->DstLeft < 0 || In->DstTop < 0 || In->DstRight <= In->DstLeft || In->DstBottom <= In->DstTop ||
      (uint32_t)In->DstRight > In->ScreenW || (uint32_t)In->DstBottom > In->ScreenH) {
    return RkgDispMpoClReject(Out, RKG_DISP_MPO_CL_REJ_OUT, Power);
  }
  Dw = (uint32_t)(In->DstRight - In->DstLeft);
  Dh = (uint32_t)(In->DstBottom - In->DstTop);
  // 行距：非 0、4 的倍数，装得下从分配左边到源矩形右边的一行
  if (In->Pitch == 0u || (In->Pitch & 3u) != 0u || (uint64_t)In->Pitch < (uint64_t)(uint32_t)In->SrcRight * 4u) {
    return RkgDispMpoClReject(Out, RKG_DISP_MPO_CL_REJ_PITCH, Power);
  }
  // 地址：分配首地址非 0、页对齐；扫描地址按源矩形起点后移 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1293-1307]，
  // 最后一行也要整行读得完（与 Esmart 表同一套 4 GiB 约束）
  Mst = In->Pa + (uint64_t)(uint32_t)In->SrcTop * In->Pitch + (uint64_t)(uint32_t)In->SrcLeft * 4u;
  if (In->Pa == 0u || (In->Pa & RKG_DISP_PA_PAGE_MASK) != 0u ||
      Mst + (uint64_t)(Sh - 1u) * In->Pitch + (uint64_t)Sw * 4u > RKG_DISP_PA_MAX) {
    return RkgDispMpoClReject(Out, RKG_DISP_MPO_CL_REJ_PA, Power);
  }
  // 缩放：1/4～4。竖向隔行取档位非 0 时（CLUSTER2 的桌面写表按缩放计划传，叠加窗口传 0），
  // 竖向因子与模式按取行之后的源高算，ACT_INFO 仍是完整的源高
  // [网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-6.1/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（vop2_setup_scale 的 ygt2/ygt4）]。
  if (RkgDispMpoClScaleAxis(Sw, Dw, &Fx, &Mx) == 0u || RkgDispMpoClScaleAxis(Sh, Dh, &Fy, &My) == 0u) {
    return RkgDispMpoClReject(Out, RKG_DISP_MPO_CL_REJ_SCALE, Power);
  }
  ShAdj = (In->Skip == RKG_DISP_SCALE_SKIP_4) ? (Sh >> 2)
          : ((In->Skip == RKG_DISP_SCALE_SKIP_2) ? (Sh >> 1) : Sh);
  if (ShAdj != Sh) {
    // 取行之后竖向可能变成不缩放或更小的缩小：模式与因子按取行之后的源高算（上限核对已按完整源高过）。
    My = (ShAdj == Dh) ? RKG_DISP_SCALE_MODE_NONE
         : ((ShAdj < Dh) ? RKG_DISP_SCALE_MODE_UP : RKG_DISP_SCALE_MODE_DOWN);
    Fy = RkgDispCalcScaleFactor(My, ShAdj, Dh);
  }
  SkipBits = (In->Skip == RKG_DISP_SCALE_SKIP_4) ? RKG_DISP_MPO_CL_CTRL1_GT4
             : ((In->Skip == RKG_DISP_SCALE_SKIP_2) ? RKG_DISP_MPO_CL_CTRL1_GT2 : 0u);
  for (I = 0u; I < RKG_DISP_MPO_CL_CHAN_COUNT; I++) {
    if (RkgDispMpoClChan[I].Win == In->Window) {
      Bus = RkgDispMpoClChan[I].Bus;
    }
  }

  // ---- 填表 ----
  P = RkgDispMpoZeroClPlan;
  P.Result = RKG_DISP_MPO_CL_OK;
  P.Power = Power;
  P.SrcW = Sw;
  P.SrcH = Sh;
  P.DstW = Dw;
  P.DstH = Dh;
  P.Mst = (uint32_t)Mst;
  P.Vir = In->Pitch / 4u;                          // VIR 的单位是 32 位字
  P.ActInfo = ((Sh - 1u) << 16) | (Sw - 1u);
  P.DspInfo = ((Dh - 1u) << 16) | (Dw - 1u);
  P.DspSt = ((uint32_t)In->DstTop << 16) | (uint32_t)In->DstLeft;
  P.SclFactor = (Fy << 16) | Fx;
  P.Ctrl1 = (My << 14) | (Mx << 12) | SkipBits;    // 隔行取位在 bit28/bit29，不隔行取时为 0
  P.Ctrl2 = (In->UvId << 5) | In->YrgbId;
  P.ClCtrl = ((On != 0u) ? RKG_DISP_MPO_CL_ENABLE : 0u) | (Bus << RKG_DISP_MPO_CL_BUS_SHIFT);
  P.FormatCode = Code;
  P.RbSwap = RbSwap;
  P.Writes = RKG_DISP_MPO_CL_WRITES;

  P.W[0].Off = Win.Offset + RKG_DISP_MPO_CL_CTRL0_OFF;
  RkgDispMpoClCscBits(In->CscWrite, In->Encoding, In->Csc, &CscMask, &CscVal);
  P.W[0].Mask = RKG_DISP_MPO_CL_FMT_MASK | CscMask;
  P.W[0].Val = P.FormatCode | CscVal;
  P.W[1].Off = Win.Offset + RKG_DISP_MPO_CL_CTRL1_OFF;
  P.W[1].Mask = RKG_DISP_MPO_CL_CTRL1_WRITE_MASK;   // 隔行取位每次都写，不隔行取时写 0
  P.W[1].Val = P.Ctrl1;
  P.W[2].Off = Win.Offset + RKG_DISP_MPO_CL_CTRL2_OFF;
  P.W[2].Mask = RKG_DISP_MPO_CL_CTRL2_MASK;
  P.W[2].Val = P.Ctrl2;
  P.W[3].Off = Win.Offset + RKG_DISP_MPO_CL_YRGB_MST_OFF;
  P.W[3].Mask = RKG_DISP_LAYER_ANY;
  P.W[3].Val = P.Mst;
  P.W[4].Off = Win.Offset + RKG_DISP_MPO_CL_VIR_OFF;
  P.W[4].Mask = RKG_DISP_LAYER_ANY;
  P.W[4].Val = P.Vir;
  P.W[5].Off = Win.Offset + RKG_DISP_MPO_CL_ACT_INFO_OFF;
  P.W[5].Mask = RKG_DISP_LAYER_ANY;
  P.W[5].Val = P.ActInfo;
  P.W[6].Off = Win.Offset + RKG_DISP_MPO_CL_DSP_INFO_OFF;
  P.W[6].Mask = RKG_DISP_LAYER_ANY;
  P.W[6].Val = P.DspInfo;
  P.W[7].Off = Win.Offset + RKG_DISP_MPO_CL_DSP_ST_OFF;
  P.W[7].Mask = RKG_DISP_LAYER_ANY;
  P.W[7].Val = P.DspSt;
  P.W[8].Off = Win.Offset + RKG_DISP_MPO_CL_SCL_FACTOR_OFF;
  P.W[8].Mask = RKG_DISP_LAYER_ANY;
  P.W[8].Val = P.SclFactor;
  P.W[9].Off = Win.Offset + RKG_DISP_MPO_CL_TRANS_OFF;
  P.W[9].Mask = RKG_DISP_LAYER_ANY;
  P.W[9].Val = 0u;                                 // TRANSFORM_OFFSET：线性写 0
  // 行缓冲半块模式：线性扫描也要这一位，放在最后两笔使能笔之前
  P.W[10].Off = Win.Offset + RKG_DISP_MPO_CL_AFBCD_OFF;
  P.W[10].Mask = RKG_DISP_MPO_CL_HALF_BLOCK_MASK;
  P.W[10].Val = RKG_DISP_MPO_CL_HALF_BLOCK_VAL;
  P.W[11].Off = Win.Offset + RKG_DISP_MPO_CL_CTRL_OFF;
  P.W[11].Mask = RKG_DISP_MPO_CL_CTRL_MASK;
  P.W[11].Val = P.ClCtrl;
  // 使能放最后，RB 交换位与它并成一笔（两个都在 WIN_CTRL0）
  P.W[12].Off = Win.Offset + RKG_DISP_MPO_CL_CTRL0_OFF;
  P.W[12].Mask = RKG_DISP_MPO_CL_ENABLE | RKG_DISP_MPO_CL_RB_SWAP_MASK;
  P.W[12].Val = ((On != 0u) ? RKG_DISP_MPO_CL_ENABLE : 0u) | ((RbSwap != 0u) ? RKG_DISP_MPO_CL_RB_SWAP_MASK : 0u);

  *Out = P;
  return P.Result;
}

// 关一个线性 Cluster：清 WIN_CTRL0 bit0 与 CLUSTER_CTRL bit0，别的位不动（格式、行缓冲、总线号都是共享位）。
uint32_t
RkgDispCalcMpoClusterCloseWrites (uint32_t Window, RKG_DISP_WIN_WRITE *Out, uint32_t Max)
{
  RKG_DISP_LAYER_WIN Win;

  if (Out == NULL || Max < 2u || RkgDispCalcMpoWinIsCluster(Window) == 0u ||
      RkgDispCalcLayerWindow(Window, &Win) == 0u) {
    return 0u;
  }
  Out[0].Off = Win.Offset + RKG_DISP_MPO_CL_CTRL0_OFF;
  Out[0].Mask = RKG_DISP_MPO_CL_ENABLE;
  Out[0].Val = 0u;
  Out[1].Off = Win.Offset + RKG_DISP_MPO_CL_CTRL_OFF;
  Out[1].Mask = RKG_DISP_MPO_CL_ENABLE;
  Out[1].Val = 0u;
  return 2u;
}

// ====================================================================================================================
// Cluster 窗口的 AFBC 写表
// ====================================================================================================================
// 寄存器、掩码与取值 [DSP-MPO-AFBC]；常量在 dispout_mpo.h 的
// AFBC 那一节。口径与上面的线性表一致：只算不写，掩码只盖本驱动管的位，使能笔排最后。
// 布局：AFBC 可以从分配里裁一块；源矩形边界按同一套规则核：
//   Wb = ⌈缓冲宽 ÷ 16⌉，行距 = Wb × 64 字节（panfrost 的 WSI 行距），WIN_VIR = Wb × 16 = 行距 ÷ 4，
//   AFBCD_VIR_WIDTH 的 [15:0] = Wb × 16（头表行距，按 16 对齐的分配宽）、[31:16] = ⌈(源宽 + 块内 x) ÷ 16⌉
//   （超块列数，按源宽加块内横向偏移算，与分配宽无关）。
//   AFBCD_PIC_OFFSET 写源 x | (源 y << 16)，PIC_SIZE 与 ACT_INFO 写源宽高，缩放按源矩形到目标矩形算。
// 行距不收输入：收进来就要与 Wb × 64 核对一次，两处算式一致才能用；本表自己算，内核的核对只管分配。

static const RKG_DISP_MPO_CL_AFBC_PLAN RkgDispMpoZeroClAfbcPlan = { 0u };

static uint32_t
RkgDispMpoClAfbcReject (RKG_DISP_MPO_CL_AFBC_PLAN *Out, uint32_t Reason, uint32_t Power)
{
  *Out = RkgDispMpoZeroClAfbcPlan;
  Out->Result = Reason;
  Out->Power = Power;
  return Reason;
}

// 分配格式 → WIN_CTRL0 的线性格式码、RB 交换位与 AFBCD_CTRL 的 AFBC 格式码（含 YTR）。
// 红蓝交换按内核格式：21、22、35 写 0，32、31 写 1；10 位（31、35）的线性格式码是 XRGB101010，
// 32 位的三种是 ARGB8888。别的格式返回 0（要经 blit 换格式）。
static uint32_t
RkgDispMpoClAfbcFormat (uint32_t Format, uint32_t *Code, uint32_t *RbSwap, uint32_t *AfbcCode)
{
  switch (Format) {
    case RKG_DISP_FMT_A8R8G8B8:
    case RKG_DISP_FMT_X8R8G8B8:
      *Code = RKG_DISP_MPO_CL_FMT_ARGB8888;
      *RbSwap = 0u;
      *AfbcCode = RKG_DISP_MPO_CL_AFBC_CODE_YTR | RKG_DISP_MPO_CL_AFBC_CODE_ARGB8888;
      return 1u;
    case RKG_DISP_MPO_FMT_A8B8G8R8:
      *Code = RKG_DISP_MPO_CL_FMT_ARGB8888;
      *RbSwap = 1u;
      *AfbcCode = RKG_DISP_MPO_CL_AFBC_CODE_YTR | RKG_DISP_MPO_CL_AFBC_CODE_ARGB8888;
      return 1u;
    case RKG_DISP_MPO_FMT_A2B10G10R10:
      *Code = RKG_DISP_MPO_CL_FMT_XRGB101010;
      *RbSwap = 1u;
      *AfbcCode = RKG_DISP_MPO_CL_AFBC_CODE_YTR | RKG_DISP_MPO_CL_AFBC_CODE_ARGB2101010;
      return 1u;
    case RKG_DISP_MPO_FMT_A2R10G10B10:
      *Code = RKG_DISP_MPO_CL_FMT_XRGB101010;
      *RbSwap = 0u;
      *AfbcCode = RKG_DISP_MPO_CL_AFBC_CODE_YTR | RKG_DISP_MPO_CL_AFBC_CODE_ARGB2101010;
      return 1u;
    default:
      return 0u;
  }
}

uint32_t
RkgDispCalcMpoClusterAfbcWrites (const RKG_DISP_MPO_CL_AFBC_IN *In, RKG_DISP_MPO_CL_AFBC_PLAN *Out)
{
  RKG_DISP_MPO_CL_AFBC_PLAN P;
  RKG_DISP_LAYER_WIN       Win;
  RKG_DISP_MPO_AFBC_SRC    AfSrc;
  uint32_t                 Bus = 0u;
  uint32_t                 Code = 0u;
  uint32_t                 RbSwap = 0u;
  uint32_t                 AfbcCode = 0u;
  uint32_t                 Wb;
  uint32_t                 Fx;
  uint32_t                 Fy;
  uint32_t                 Mx;
  uint32_t                 My;
  uint32_t                 Sw;
  uint32_t                 Sh;
  uint32_t                 Dw;
  uint32_t                 Dh;
  uint32_t                 ShAdj;
  uint32_t                 SkipBits;
  uint32_t                 Power;
  uint32_t                 CscMask;
  uint32_t                 CscVal;
  uint32_t                 I;

  if (Out == NULL) {
    return RKG_DISP_MPO_CL_REJ_PARAM;
  }
  *Out = RkgDispMpoZeroClAfbcPlan;
  if (In == NULL) {
    return RkgDispMpoClAfbcReject(Out, RKG_DISP_MPO_CL_REJ_PARAM, RKG_DISP_MPO_CL_PD_OK);
  }
  if (RkgDispCalcMpoWinIsCluster(In->Window) == 0u || RkgDispCalcLayerWindow(In->Window, &Win) == 0u) {
    return RkgDispMpoClAfbcReject(Out, RKG_DISP_MPO_CL_REJ_WINDOW, RKG_DISP_MPO_CL_PD_OK);
  }
  if (RkgDispMpoClAfbcFormat(In->Format, &Code, &RbSwap, &AfbcCode) == 0u) {
    return RkgDispMpoClAfbcReject(Out, RKG_DISP_MPO_CL_REJ_FORMAT, RKG_DISP_MPO_CL_PD_OK);
  }
  // 电源：有一位不是 0 就不开，写清是父域还是本域；同一个原因只写第一次由调用方记
  Power = RkgDispCalcMpoClusterPower(In->Window, In->SysStatus0);
  if (Power != RKG_DISP_MPO_CL_PD_OK) {
    return RkgDispMpoClAfbcReject(Out, RKG_DISP_MPO_CL_REJ_POWER, Power);
  }
  // 读通道号：与线性表同一条判据（有效 0x1～0xE，同一个窗口的两个号不能相同）
  if (In->YrgbId == 0u || In->YrgbId > RKG_DISP_MPO_WIN_ID_MAX || In->UvId == 0u ||
      In->UvId > RKG_DISP_MPO_WIN_ID_MAX || In->YrgbId == In->UvId) {
    return RkgDispMpoClAfbcReject(Out, RKG_DISP_MPO_CL_REJ_IDS, Power);
  }
  // 源宽高：为正、不超过 4096×4320（硬件上限），屏宽高不为 0（目标矩形按它核）
  if (In->SrcW == 0u || In->SrcH == 0u || In->SrcW > RKG_DISP_MPO_WIN_MAX_W || In->SrcH > RKG_DISP_MPO_WIN_MAX_H ||
      In->ScreenW == 0u || In->ScreenH == 0u) {
    return RkgDispMpoClAfbcReject(Out, RKG_DISP_MPO_CL_REJ_RECT, Power);
  }
  // 缓冲行距、头表与 [15:0] 的行距始终按分配算；源矩形只决定解码起点、有效尺寸、超块列数与缩放。
  // 源矩形规则由与核对共用的函数判，失败时一笔不写。
  if (RkgDispMpoAfbcSource(In->SrcLeft, In->SrcTop, In->SrcW, In->SrcH, In->BufW, In->BufH, In->Skip, &AfSrc) == 0u) {
    return RkgDispMpoClAfbcReject(Out, RKG_DISP_MPO_CL_REJ_LAYOUT, Power);
  }
  // 目标矩形：非负、宽高为正、整个在屏内
  if (In->DstLeft < 0 || In->DstTop < 0 || In->DstRight <= In->DstLeft || In->DstBottom <= In->DstTop ||
      (uint32_t)In->DstRight > In->ScreenW || (uint32_t)In->DstBottom > In->ScreenH) {
    return RkgDispMpoClAfbcReject(Out, RKG_DISP_MPO_CL_REJ_OUT, Power);
  }
  Dw = (uint32_t)(In->DstRight - In->DstLeft);
  Dh = (uint32_t)(In->DstBottom - In->DstTop);
  Sw = AfSrc.Width;
  Sh = AfSrc.Height;
  // 地址：非 0、页对齐、整字放得进 32 位（缓冲整块的长度由分配时的核对保证）
  if (In->Pa == 0u || (In->Pa & RKG_DISP_PA_PAGE_MASK) != 0u || In->Pa >= RKG_DISP_PA_MAX) {
    return RkgDispMpoClAfbcReject(Out, RKG_DISP_MPO_CL_REJ_PA, Power);
  }
  // 缩放：1/4～4，隔行取的口径与线性表相同
  if (RkgDispMpoClScaleAxis(Sw, Dw, &Fx, &Mx) == 0u || RkgDispMpoClScaleAxis(Sh, Dh, &Fy, &My) == 0u) {
    return RkgDispMpoClAfbcReject(Out, RKG_DISP_MPO_CL_REJ_SCALE, Power);
  }
  ShAdj = (In->Skip == RKG_DISP_SCALE_SKIP_4) ? (Sh >> 2)
          : ((In->Skip == RKG_DISP_SCALE_SKIP_2) ? (Sh >> 1) : Sh);
  if (ShAdj != Sh) {
    My = (ShAdj == Dh) ? RKG_DISP_SCALE_MODE_NONE
         : ((ShAdj < Dh) ? RKG_DISP_SCALE_MODE_UP : RKG_DISP_SCALE_MODE_DOWN);
    Fy = RkgDispCalcScaleFactor(My, ShAdj, Dh);
  }
  SkipBits = (In->Skip == RKG_DISP_SCALE_SKIP_4) ? RKG_DISP_MPO_CL_CTRL1_GT4
             : ((In->Skip == RKG_DISP_SCALE_SKIP_2) ? RKG_DISP_MPO_CL_CTRL1_GT2 : 0u);
  for (I = 0u; I < RKG_DISP_MPO_CL_CHAN_COUNT; I++) {
    if (RkgDispMpoClChan[I].Win == In->Window) {
      Bus = RkgDispMpoClChan[I].Bus;
    }
  }
  Wb = (In->BufW + RKG_DISP_MPO_CL_AFBC_BLOCK - 1u) / RKG_DISP_MPO_CL_AFBC_BLOCK;

  // ---- 填表 ----
  P = RkgDispMpoZeroClAfbcPlan;
  P.Result = RKG_DISP_MPO_CL_OK;
  P.Power = Power;
  P.BufW = In->BufW;
  P.BufH = In->BufH;
  P.SrcW = Sw;
  P.SrcH = Sh;
  P.DstW = Dw;
  P.DstH = Dh;
  P.TileW = AfSrc.TileNum;                         // 超块列数按源宽加块内横向偏移算
  P.Mst = (uint32_t)In->Pa;
  P.Vir = Wb * RKG_DISP_MPO_CL_AFBC_BLOCK;         // 行距（Wb × 64 字节）÷ 4，Wb 按分配宽算
  P.ActInfo = ((Sh - 1u) << 16) | (Sw - 1u);
  P.DspInfo = ((Dh - 1u) << 16) | (Dw - 1u);
  P.DspSt = ((uint32_t)In->DstTop << 16) | (uint32_t)In->DstLeft;
  P.SclFactor = (Fy << 16) | Fx;
  P.Ctrl1 = (My << 14) | (Mx << 12) | SkipBits;
  P.Ctrl2 = (In->UvId << 5) | In->YrgbId;
  P.ClCtrl = RKG_DISP_MPO_CL_ENABLE | RKG_DISP_MPO_CL_AFBC_ENABLE | (Bus << RKG_DISP_MPO_CL_BUS_SHIFT);
  P.FormatCode = Code;
  P.RbSwap = RbSwap;
  P.AfbcCode = AfbcCode;
  // [31:16] 超块列数按源矩形、[15:0] 头表行距按分配宽（厂商内核 pic_vir_width 与 tile_num 两个字段同一个寄存器）
  // [参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:3558-3559、ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:8608-8609]。
  P.VirWidth = (AfSrc.TileNum << 16) | (Wb * RKG_DISP_MPO_CL_AFBC_BLOCK);
  P.PicSize = P.ActInfo;
  P.PicOffset = (AfSrc.Top << 16) | AfSrc.Left;
  P.TransformOffset = AfSrc.OffsetX | (AfSrc.OffsetY << 16);
  P.DspOffset = P.DspSt;
  P.Writes = RKG_DISP_MPO_CL_AFBC_WRITES;

  P.W[0].Off = Win.Offset + RKG_DISP_MPO_CL_CTRL0_OFF;
  RkgDispMpoClCscBits(In->CscWrite, In->Encoding, In->Csc, &CscMask, &CscVal);
  P.W[0].Mask = RKG_DISP_MPO_CL_FMT_MASK | CscMask;
  P.W[0].Val = (P.FormatCode << RKG_DISP_MPO_CL_FMT_SHIFT) | CscVal;   // 格式字段在 [5:1]，FormatCode 本身是字段值
  P.W[1].Off = Win.Offset + RKG_DISP_MPO_CL_CTRL1_OFF;
  P.W[1].Mask = RKG_DISP_MPO_CL_CTRL1_WRITE_MASK;   // 隔行取位每次都写，不隔行取时写 0
  P.W[1].Val = P.Ctrl1;
  P.W[2].Off = Win.Offset + RKG_DISP_MPO_CL_CTRL2_OFF;
  P.W[2].Mask = RKG_DISP_MPO_CL_CTRL2_MASK;
  P.W[2].Val = P.Ctrl2;
  P.W[3].Off = Win.Offset + RKG_DISP_MPO_CL_YRGB_MST_OFF;
  P.W[3].Mask = RKG_DISP_LAYER_ANY;
  P.W[3].Val = P.Mst;
  P.W[4].Off = Win.Offset + RKG_DISP_MPO_CL_VIR_OFF;
  P.W[4].Mask = RKG_DISP_MPO_CL_VIR_MASK;          // [15:0]：AFBC 时硬件不用它，照写让字段确定
  P.W[4].Val = P.Vir;
  P.W[5].Off = Win.Offset + RKG_DISP_MPO_CL_ACT_INFO_OFF;
  P.W[5].Mask = RKG_DISP_LAYER_ANY;
  P.W[5].Val = P.ActInfo;
  P.W[6].Off = Win.Offset + RKG_DISP_MPO_CL_DSP_INFO_OFF;
  P.W[6].Mask = RKG_DISP_LAYER_ANY;
  P.W[6].Val = P.DspInfo;
  P.W[7].Off = Win.Offset + RKG_DISP_MPO_CL_DSP_ST_OFF;
  P.W[7].Mask = RKG_DISP_LAYER_ANY;
  P.W[7].Val = P.DspSt;
  P.W[8].Off = Win.Offset + RKG_DISP_MPO_CL_SCL_FACTOR_OFF;
  P.W[8].Mask = RKG_DISP_LAYER_ANY;
  P.W[8].Val = P.SclFactor;
  P.W[9].Off = Win.Offset + RKG_DISP_MPO_CL_TRANS_OFF;
  P.W[9].Mask = RKG_DISP_LAYER_ANY;
  P.W[9].Val = P.TransformOffset;                  // 不旋转不镜像：块内 x 与块内 y（半块模式取 8 行的余数）
  P.W[10].Off = Win.Offset + RKG_DISP_MPO_CL_AFBC_OUT_CTRL_OFF;
  P.W[10].Mask = RKG_DISP_MPO_CL_AFBC_GATE_MASK;
  P.W[10].Val = RKG_DISP_MPO_CL_AFBC_GATE_VAL;
  P.W[11].Off = Win.Offset + RKG_DISP_MPO_CL_AFBC_ROTATE_OFF;
  P.W[11].Mask = RKG_DISP_MPO_CL_AFBC_ROTATE_MASK;
  P.W[11].Val = 0u;
  P.W[12].Off = Win.Offset + RKG_DISP_MPO_CL_HDR_PTR_OFF;
  P.W[12].Mask = RKG_DISP_LAYER_ANY;
  P.W[12].Val = P.Mst;                             // 超块头与数据同一起点
  P.W[13].Off = Win.Offset + RKG_DISP_MPO_CL_AFBC_VIRW_OFF;
  P.W[13].Mask = RKG_DISP_LAYER_ANY;
  P.W[13].Val = P.VirWidth;
  P.W[14].Off = Win.Offset + RKG_DISP_MPO_CL_AFBC_PICSZ_OFF;
  P.W[14].Mask = RKG_DISP_LAYER_ANY;
  P.W[14].Val = P.PicSize;
  P.W[15].Off = Win.Offset + RKG_DISP_MPO_CL_AFBC_PICOFF_OFF;
  P.W[15].Mask = RKG_DISP_LAYER_ANY;
  P.W[15].Val = P.PicOffset;
  P.W[16].Off = Win.Offset + RKG_DISP_MPO_CL_AFBC_DSPOFF_OFF;
  P.W[16].Mask = RKG_DISP_LAYER_ANY;
  P.W[16].Val = P.DspOffset;
  // AFBC 格式码与行缓冲半块位在同一个寄存器，并成一笔
  P.W[17].Off = Win.Offset + RKG_DISP_MPO_CL_AFBCD_OFF;
  P.W[17].Mask = RKG_DISP_MPO_CL_AFBC_CTRL_MASK;
  P.W[17].Val = (P.AfbcCode << 2) | RKG_DISP_MPO_CL_HALF_BLOCK_VAL;
  P.W[18].Off = Win.Offset + RKG_DISP_MPO_CL_CTRL_OFF;
  P.W[18].Mask = RKG_DISP_MPO_CL_CTRL_MASK;
  P.W[18].Val = P.ClCtrl;
  // 使能放最后，RB 交换位与它并成一笔（两个都在 WIN_CTRL0）
  P.W[19].Off = Win.Offset + RKG_DISP_MPO_CL_CTRL0_OFF;
  P.W[19].Mask = RKG_DISP_MPO_CL_ENABLE | RKG_DISP_MPO_CL_RB_SWAP_MASK;
  P.W[19].Val = RKG_DISP_MPO_CL_ENABLE | ((RbSwap != 0u) ? RKG_DISP_MPO_CL_RB_SWAP_MASK : 0u);

  *Out = P;
  return P.Result;
}

static void
RkgDispMpoWhySet (RKG_DISP_WRITE_WHY *Why, const char *Field, uint64_t Value, const char *Need, uint32_t HasLimit,
                  uint64_t Limit)
{
  Why->Field = Field;
  Why->Value = Value;
  Why->Need = Need;
  Why->HasLimit = HasLimit;
  Why->Limit = Limit;
}

// 拒绝码到字段的对照：判据与 RkgDispCalcMpoClusterOpenWrites、RkgDispCalcMpoClusterAfbcWrites 的核对逐条对应，
// 一个码有几种不满足时按核对的先后取第一种。
void
RkgDispCalcMpoClWhy (uint32_t Result, const RKG_DISP_MPO_CL_IN *Lin, const RKG_DISP_MPO_CL_AFBC_IN *Afbc,
                     RKG_DISP_WRITE_WHY *Why)
{
  RKG_DISP_MPO_AFBC_SRC AfSrc;
  uint32_t              Window;
  uint32_t              Format;
  uint32_t Status0;
  uint32_t Yrgb;
  uint32_t Uv;
  uint32_t ScreenW;
  uint32_t ScreenH;
  uint32_t Sw;
  uint32_t Sh;
  int32_t  DstRight;
  int32_t  DstBottom;
  uint64_t Pa;

  if (Why == NULL) {
    return;
  }
  RkgDispMpoWhySet(Why, NULL, 0u, NULL, 0u, 0u);
  if (Result == RKG_DISP_MPO_CL_OK || (Lin == NULL && Afbc == NULL)) {
    return;
  }
  if (Lin != NULL) {
    Window = Lin->Window;
    Format = Lin->Format;
    Status0 = Lin->SysStatus0;
    Yrgb = Lin->YrgbId;
    Uv = Lin->UvId;
    ScreenW = Lin->ScreenW;
    ScreenH = Lin->ScreenH;
    Sw = (Lin->SrcRight > Lin->SrcLeft) ? (uint32_t)(Lin->SrcRight - Lin->SrcLeft) : 0u;
    Sh = (Lin->SrcBottom > Lin->SrcTop) ? (uint32_t)(Lin->SrcBottom - Lin->SrcTop) : 0u;
    DstRight = Lin->DstRight;
    DstBottom = Lin->DstBottom;
    Pa = Lin->Pa;
  } else {
    Window = Afbc->Window;
    Format = Afbc->Format;
    Status0 = Afbc->SysStatus0;
    Yrgb = Afbc->YrgbId;
    Uv = Afbc->UvId;
    ScreenW = Afbc->ScreenW;
    ScreenH = Afbc->ScreenH;
    Sw = Afbc->SrcW;
    Sh = Afbc->SrcH;
    DstRight = Afbc->DstRight;
    DstBottom = Afbc->DstBottom;
    Pa = Afbc->Pa;
  }
  switch (Result) {
    case RKG_DISP_MPO_CL_REJ_WINDOW:
      RkgDispMpoWhySet(Why, "window", Window, "cluster1 (1), cluster2 (6) or cluster3 (7)", 0u, 0u);
      break;
    case RKG_DISP_MPO_CL_REJ_FORMAT:
      RkgDispMpoWhySet(Why, "format", Format, (Lin != NULL) ? "21, 22 or 32 (linear)" : "21, 22, 32, 31 or 35 (afbc)",
                       0u, 0u);
      break;
    case RKG_DISP_MPO_CL_REJ_POWER:
      RkgDispMpoWhySet(Why, "sys_status0", Status0, "bits 8..11 (the cluster power domains) all 0", 0u, 0u);
      break;
    case RKG_DISP_MPO_CL_REJ_IDS:
      RkgDispMpoWhySet(Why, "axi read ids (yrgb << 8 | uv)", ((uint64_t)Yrgb << 8) | Uv,
                       "two different ids in 1..14", 0u, 0u);
      break;
    case RKG_DISP_MPO_CL_REJ_RECT:
      if (ScreenW == 0u || ScreenH == 0u) {
        RkgDispMpoWhySet(Why, "screen width x height", ((uint64_t)ScreenW << 32) | ScreenH, "both not 0", 0u, 0u);
      } else if (Lin != NULL && (Lin->SrcLeft != 0 || Lin->SrcTop != 0)) {
        RkgDispMpoWhySet(Why, "source left (top)", (uint64_t)(uint32_t)((Lin->SrcLeft != 0) ? Lin->SrcLeft : Lin->SrcTop),
                         "0 (the desktop window scans the whole buffer)", 0u, 0u);
      } else if (Sw == 0u || Sw > RKG_DISP_MPO_WIN_MAX_W) {
        RkgDispMpoWhySet(Why, "source width", Sw, "1 up to", 1u, RKG_DISP_MPO_WIN_MAX_W);
      } else {
        RkgDispMpoWhySet(Why, "source height", Sh, "1 up to", 1u, RKG_DISP_MPO_WIN_MAX_H);
      }
      break;
    case RKG_DISP_MPO_CL_REJ_OUT:
      if (DstRight <= 0 || (uint32_t)DstRight > ScreenW) {
        RkgDispMpoWhySet(Why, "destination right", (uint64_t)(uint32_t)DstRight,
                         "right of the left edge and not above the screen width", 1u, ScreenW);
      } else {
        RkgDispMpoWhySet(Why, "destination bottom", (uint64_t)(uint32_t)DstBottom,
                         "below the top edge and not above the screen height", 1u, ScreenH);
      }
      break;
    case RKG_DISP_MPO_CL_REJ_PITCH:
      RkgDispMpoWhySet(Why, "pitch", (Lin != NULL) ? Lin->Pitch : 0u,
                       "a non-zero multiple of 4 and at least the source width x 4 =", 1u, (uint64_t)Sw * 4u);
      break;
    case RKG_DISP_MPO_CL_REJ_PA:
      RkgDispMpoWhySet(Why, "pa", Pa, "not 0, page aligned, the whole buffer below", 1u, RKG_DISP_PA_MAX);
      break;
    case RKG_DISP_MPO_CL_REJ_SCALE:
      RkgDispMpoWhySet(Why, "source width", Sw, "between 1/4 and 4 times the destination width", 1u,
                       (DstRight > 0) ? (uint64_t)(uint32_t)DstRight : 0u);
      break;
    case RKG_DISP_MPO_CL_REJ_LAYOUT:
      if (Afbc != NULL &&
          RkgDispMpoAfbcSource(Afbc->SrcLeft, Afbc->SrcTop, Afbc->SrcW, Afbc->SrcH, Afbc->BufW, Afbc->BufH,
                               Afbc->Skip, &AfSrc) == 0u) {
        switch (AfSrc.Field) {
          case RKG_DISP_MPO_F_SRC_LEFT:
            RkgDispMpoWhySet(Why, "afbc source left", AfSrc.Value, AfSrc.Why, 0u, 0u);
            break;
          case RKG_DISP_MPO_F_SRC_TOP:
            RkgDispMpoWhySet(Why, "afbc source top", AfSrc.Value, AfSrc.Why, 0u, 0u);
            break;
          case RKG_DISP_MPO_F_SRC_RIGHT:
            RkgDispMpoWhySet(Why, "afbc source right", AfSrc.Value, AfSrc.Why, 1u, Afbc->BufW);
            break;
          case RKG_DISP_MPO_F_SRC_BOTTOM:
            RkgDispMpoWhySet(Why, "afbc source bottom", AfSrc.Value, AfSrc.Why, 1u, Afbc->BufH);
            break;
          case RKG_DISP_MPO_F_AFBC_TOP_GT4:
            RkgDispMpoWhySet(Why, "afbc source top", AfSrc.Value, AfSrc.Why, 0u, 0u);
            break;
          case RKG_DISP_MPO_F_AFBC_TOP_GT2:
            RkgDispMpoWhySet(Why, "afbc source top", AfSrc.Value, AfSrc.Why, 0u, 0u);
            break;
          case RKG_DISP_MPO_F_ALLOC_WIDTH:
            RkgDispMpoWhySet(Why, "afbc allocation width", Afbc->BufW, AfSrc.Why, 0u, 0u);
            break;
          default:
            RkgDispMpoWhySet(Why, "afbc allocation height", Afbc->BufH, AfSrc.Why, 0u, 0u);
            break;
        }
      } else {
        RkgDispMpoWhySet(Why, "afbc source rectangle", 0u, "a rectangle inside the allocation whose top fits the line skip", 0u,
                         0u);
      }
      break;
    default:
      RkgDispMpoWhySet(Why, "cluster table result", Result, "0 (ok)", 0u, 0u);
      break;
  }
}

// 结果码的固定英文说明（日志与诊断用）。不认识的值返回 "unknown"。
const char *
RkgDispCalcMpoClName (uint32_t Result)
{
  switch (Result) {
    case RKG_DISP_MPO_CL_OK:
      return "ok";
    case RKG_DISP_MPO_CL_REJ_PARAM:
      return "bad parameter";
    case RKG_DISP_MPO_CL_REJ_WINDOW:
      return "the window is not one of cluster1..3";
    case RKG_DISP_MPO_CL_REJ_FORMAT:
      return "the format is not one of the three 32-bit rgb formats";
    case RKG_DISP_MPO_CL_REJ_POWER:
      return "a cluster power-domain bit in sys_status0 is not 0";
    case RKG_DISP_MPO_CL_REJ_RECT:
      return "the source rect is negative, empty or larger than 4096x4320, or the mode is empty";
    case RKG_DISP_MPO_CL_REJ_OUT:
      return "the destination rect is not fully inside the mode";
    case RKG_DISP_MPO_CL_REJ_PITCH:
      return "the pitch is 0, not a multiple of 4, or shorter than one source row";
    case RKG_DISP_MPO_CL_REJ_PA:
      return "the scan address is 0, not page aligned, or the last row runs past 4 GiB";
    case RKG_DISP_MPO_CL_REJ_IDS:
      return "a read channel id is 0 or above 0xE, or the two ids of the window are equal";
    case RKG_DISP_MPO_CL_REJ_SCALE:
      return "the scale factor is outside 1/4 to 4";
    case RKG_DISP_MPO_CL_REJ_LAYOUT:
      return "the afbc source rectangle is outside the allocation, or its top does not fit the line skip";
    default:
      return "unknown";
  }
}

// 电源子结论的固定英文说明（日志与诊断用）。
const char *
RkgDispCalcMpoClPowerName (uint32_t Result)
{
  switch (Result) {
    case RKG_DISP_MPO_CL_PD_OK:
      return "ok";
    case RKG_DISP_MPO_CL_PD_PARAM:
      return "the window is not one of cluster0..3";
    case RKG_DISP_MPO_CL_PD_PARENT:
      return "the parent domain cluster0 is off";
    case RKG_DISP_MPO_CL_PD_SELF:
      return "this window's power domain is off";
    default:
      return "unknown";
  }
}

// ---- 两个 DDI 的计数与日志限频 -----------------------------------------------------------------------------------
uint32_t
RkgDispCalcMpoLogDue (uint32_t Nth, uint32_t Changed)
{
  if (Nth == 0u) {
    return 0u;
  }
  if (Nth <= RKG_DISP_MPO_LOG_FIRST || (Nth % RKG_DISP_MPO_LOG_EVERY) == 0u || Changed != 0u) {
    return 1u;
  }
  return 0u;
}

// 核对放行的平面配置键（定义见 dispout_mpo.h）。FNV-1a 按 32 位字逐字节折入，字节序固定为低位在前，
// 主机单测与内核得到同一个键。
static uint32_t
RkgDispMpoPassKeyMix (uint32_t Hash, uint32_t Word)
{
  uint32_t b;

  for (b = 0u; b < 4u; b++) {
    Hash ^= (Word >> (8u * b)) & 0xFFu;
    Hash *= 16777619u;                               // FNV-1a 的 32 位素数
  }
  return Hash;
}

uint32_t
RkgDispCalcMpoPassKey (const RKG_DISP_MPO_PASS_PLANE *Planes, uint32_t Count)
{
  uint32_t Hash = 2166136261u;                       // FNV-1a 的 32 位起始值
  uint32_t i;

  if (Planes == NULL) {
    Count = 0u;
  }
  Hash = RkgDispMpoPassKeyMix(Hash, Count);
  for (i = 0u; i < Count; i++) {
    Hash = RkgDispMpoPassKeyMix(Hash, Planes[i].Layer);
    Hash = RkgDispMpoPassKeyMix(Hash, Planes[i].Window);
    Hash = RkgDispMpoPassKeyMix(Hash, Planes[i].Format);
    Hash = RkgDispMpoPassKeyMix(Hash, Planes[i].ColorSpace);
  }
  return (Hash != 0u) ? Hash : 1u;
}

// 多平面翻页的拒绝行与通过行的限频（门槛见 dispout_mpo.h）。每帧都可能来，所以没有"结果变了也写"这一条：
// 拒绝的原因、平面与返回码每一行都写全，前 16 次够看清是哪一种。
uint32_t
RkgDispCalcMpoFlipLogDue (uint32_t Nth)
{
  if (Nth == 0u) {
    return 0u;
  }
  return (Nth <= RKG_DISP_MPO_FLIP_LOG_FIRST || (Nth % RKG_DISP_MPO_FLIP_LOG_EVERY) == 0u) ? 1u : 0u;
}

// 第 3 版调用的分类（定义见 dispout_mpo.h）。开着的平面优先：只要有一个开着就是一次要上屏的呈现。
uint32_t
RkgDispCalcMpoRawKind (const RKG_DISP_MPO_RAW_PLANE *Planes, uint32_t Count)
{
  uint32_t i;
  uint32_t WithId = 0u;

  if (Planes == NULL || Count == 0u) {
    return RKG_DISP_MPO_RAW_KIND_OFF_SYS;
  }
  for (i = 0u; i < Count; i++) {
    if (Planes[i].Enabled != 0u) {
      return RKG_DISP_MPO_RAW_KIND_PRESENT;
    }
    if (Planes[i].PresentId != 0u) {
      WithId = 1u;
    }
  }
  return (WithId != 0u) ? RKG_DISP_MPO_RAW_KIND_OFF_ID : RKG_DISP_MPO_RAW_KIND_OFF_SYS;
}

const char *
RkgDispCalcMpoRawKindName (uint32_t Kind)
{
  switch (Kind) {
    case RKG_DISP_MPO_RAW_KIND_PRESENT:
      return "present (a plane is enabled)";
    case RKG_DISP_MPO_RAW_KIND_OFF_ID:
      return "present that turns the planes off (no plane enabled, a present id is set)";
    case RKG_DISP_MPO_RAW_KIND_OFF_SYS:
      return "system plane off (no plane enabled, every present id is 0)";
    default:
      return "unknown";
  }
}

uint32_t
RkgDispCalcMpoRawDue (uint32_t Nth, uint32_t OffNth)
{
  if (Nth == 0u) {
    return 0u;
  }
  if (Nth <= RKG_DISP_MPO_RAW_FIRST) {
    return 1u;
  }
  return (OffNth >= 1u && OffNth <= RKG_DISP_MPO_RAW_OFF) ? 1u : 0u;
}

// 翻页的合成后参数变化行（判据见 dispout_mpo.h）。
uint32_t
RkgDispCalcMpoFlipPostDue (const RKG_DISP_MPO_POSTCOMP_IN *Last, const RKG_DISP_MPO_POSTCOMP_IN *Now, uint32_t Lines)
{
  if (Last == NULL || Now == NULL || Lines >= RKG_DISP_MPO_FLIP_POST_LINES) {
    return 0u;
  }
  if (Last->Flags == Now->Flags && Last->SrcLeft == Now->SrcLeft && Last->SrcTop == Now->SrcTop &&
      Last->SrcRight == Now->SrcRight && Last->SrcBottom == Now->SrcBottom && Last->DstLeft == Now->DstLeft &&
      Last->DstTop == Now->DstTop && Last->DstRight == Now->DstRight && Last->DstBottom == Now->DstBottom &&
      Last->Rotation == Now->Rotation) {
    return 0u;
  }
  return 1u;
}

uint32_t
RkgDispCalcMpoSourceBit (uint32_t Source)
{
  return (Source < RKG_DISP_MPO_SRC_COUNT) ? (1u << Source) : 0u;
}

void
RkgDispCalcMpoTally (uint32_t Mask, uint32_t PlaneCount, uint32_t Supported, RKG_DISP_MPO_TALLY *Out)
{
  static const RKG_DISP_MPO_TALLY Zero = { { 0u } };
  uint32_t                        s;

  if (Out == NULL) {
    return;
  }
  *Out = Zero;
  for (s = 0u; s < RKG_DISP_MPO_SRC_COUNT; s++) {
    if ((Mask & (1u << s)) == 0u) {
      continue;
    }
    Out->Calls[s] = 1u;
    if (Supported != 0u) {
      Out->Pass[s] = 1u;
    } else {
      Out->Reject[s] = 1u;
    }
  }
  if ((Mask & ((1u << RKG_DISP_MPO_SRC_COUNT) - 1u)) != 0u) {
    return;
  }
  // 没有合法源：平面数为 0 是关平面（核对放行）；否则是平面表或源号有错，核对已经拒了并写了原因
  if (PlaneCount == 0u) {
    Out->Empty = 1u;
  } else {
    Out->NoSource = 1u;
  }
}

// 整次调用因一个源被拒时，同一次调用里其它源的归属：这些源的平面没有被单独判过，它们的拒绝是整次结论带出来的。
// 回 Mask 去掉失败源的那一位。失败源越界时它没有自己的计数格，整份 Mask 都算"别的源"。
uint32_t
RkgDispCalcMpoOtherSources (uint32_t Mask, uint32_t FailingSource)
{
  uint32_t Valid = Mask & ((1u << RKG_DISP_MPO_SRC_COUNT) - 1u);

  if (FailingSource >= RKG_DISP_MPO_SRC_COUNT) {
    return Valid;
  }
  return Valid & ~(1u << FailingSource);
}

uint32_t
RkgDispCalcMpoCapsDiffer (const RKG_DISP_MPO_CAPS *A, const RKG_DISP_MPO_CAPS *B)
{
  if (A == NULL || B == NULL) {
    return 1u;
  }
  return (A->MaxPlanes != B->MaxPlanes || A->MaxRgbPlanes != B->MaxRgbPlanes || A->MaxYuvPlanes != B->MaxYuvPlanes ||
          A->Caps != B->Caps || A->MaxStretchBits != B->MaxStretchBits || A->MaxShrinkBits != B->MaxShrinkBits)
             ? 1u
             : 0u;
}

// 规格化正数 = (1.尾数) × 2^(指数 − 127)。千分之一的整数 = (尾数 | 1 << 23) × 1000 × 2^(指数 − 150)，
// 尾数补上隐含的 1 后最多 24 位，乘 1000 不超过 34 位，用 64 位算；指数大到移位溢出时按饱和处理。
uint32_t
RkgDispCalcMpoFactorMilli (uint32_t Bits)
{
  uint32_t Exp = (Bits >> 23) & 0xFFu;
  uint64_t M;
  int32_t  Sh;

  if (Bits == 0u) {
    return 0u;
  }
  if ((Bits & 0x80000000u) != 0u || Exp == 0u || Exp == 0xFFu) {
    return 0xFFFFFFFFu;
  }
  M = ((uint64_t)(Bits & 0x007FFFFFu) | 0x00800000ull) * 1000ull;
  Sh = (int32_t)Exp - 150;
  if (Sh < 0) {
    return (Sh <= -63) ? 0u : (uint32_t)(M >> (uint32_t)(-Sh));
  }
  if (Sh > 28 || (M << (uint32_t)Sh) > 0xFFFFFFFEull) {
    return 0xFFFFFFFEu;
  }
  return (uint32_t)(M << (uint32_t)Sh);
}

// ---- 被拒翻转要记成已扫的各层编号 ---------------------------------------------------------------
// 只算"哪一层记哪个编号"：层 0 与两个叠加层各一格，写进 MpoScanId / Src[].ScanPresentId 由调用方做。
void
RkgDispCalcMpoRefuseIds (const RKG_DISP_MPO_REFUSE_LAYER *Layers, uint32_t Count, uint64_t *Id)
{
  uint32_t i;

  if (Id == NULL) {
    return;
  }
  for (i = 0; i < RKG_DISP_MPO_MAX_PLANES; i++) {
    Id[i] = 0u;
  }
  for (i = 0; Layers != NULL && i < Count; i++) {
    if (Layers[i].Layer >= RKG_DISP_MPO_MAX_PLANES) {
      continue;                                  // 层号越界：不占一层（那一层的编号报不出去，拒绝行里有它）
    }
    Id[Layers[i].Layer] = Layers[i].PresentId;
  }
}

// 从平面表算拒绝之后要记成已扫的各层编号与层 0 的三项（层号/编号对：见 RkgDispCalcMpoRefuseIds）。
void
RkgDispCalcMpoRefusePlan (const RKG_DISP_MPO_REFUSE_TABLE *Table, uint64_t *Id, uint32_t *DeskSegment,
                          uint64_t *DeskAddr, uint64_t *DeskPresentId)
{
  RKG_DISP_MPO_REFUSE_LAYER L[RKG_DISP_MPO_MAX_PLANES];
  uint32_t                  i;

  if (Id != NULL) {
    for (i = 0; i < RKG_DISP_MPO_MAX_PLANES; i++) {
      Id[i] = 0u;
    }
  }
  if (DeskSegment != NULL) {
    *DeskSegment = 0u;
  }
  if (DeskAddr != NULL) {
    *DeskAddr = 0u;
  }
  if (DeskPresentId != NULL) {
    *DeskPresentId = 0u;
  }
  if (Table == NULL) {
    return;
  }
  for (i = 0; Table != NULL && i < Table->Count && i < RKG_DISP_MPO_MAX_PLANES; i++) {
    L[i].Layer = Table->P[i].Layer;
    L[i].PresentId = Table->P[i].PresentId;
    // 开着的层 0：这一笔的桌面地址与编号由它给（层 0 在表里的次序不限）。
    if (Table->P[i].Layer == 0u && (Table->P[i].InFlags & 1u) != 0u) {
      if (DeskSegment != NULL) {
        *DeskSegment = Table->P[i].Segment;
      }
      if (DeskAddr != NULL) {
        *DeskAddr = Table->P[i].Addr;
      }
      if (DeskPresentId != NULL) {
        *DeskPresentId = Table->P[i].PresentId;
      }
    }
  }
  RkgDispCalcMpoRefuseIds(L, (Table != NULL) ? Table->Count : 0u, Id);
}

// 平面表读不读得出来。读不出来的四种输入按 WDK 由系统与用户态保证，出现就说明是缺陷：拒绝行照写、返回码保留。
uint32_t
RkgDispCalcMpoCallReadable (uint32_t Version, uint32_t PlaneCount, uint32_t TableNull, uint32_t FirstNull,
                            uint32_t Source)
{
  if (Source >= RKG_DISP_MPO_SRC_COUNT) {
    return 0u;
  }
  if (Version != 3u) {
    return 1u;                                   // 第 1 版没有平面表，段与地址在入参里
  }
  if (PlaneCount > RKG_DISP_MPO_MAX_PLANES) {
    return 0u;
  }
  if (PlaneCount != 0u && TableNull != 0u) {
    return 0u;
  }
  if (PlaneCount != 0u && FirstNull < PlaneCount) {
    return 0u;
  }
  return 1u;
}
