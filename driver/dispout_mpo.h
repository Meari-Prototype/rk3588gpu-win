// dispout_mpo.h：多平面叠加——图层池规划的类型与原型（每口的桌面窗口与叠加窗口表，或不可用的原因），
// 以及启用前三条只读核对与三笔读改写的类型与原型。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：DSP-MPO-POOL、DSP-MPO-CHECK、DSP-MPO-AFBC、DSP-MPO-FLIP、DSP-MPO-VSYNC
// 窗口、槽、混合器、读通道号与电源域的寄存器事实 [EXT-VOP]。
//
// 为什么放纯头：写窗口、提交、撤回要访问 ntddk.h 与硬件；而"哪个窗口放第几个槽、用哪个混合器、取哪一对
// 读通道号"只是表与算术，放本头就能在电脑上核对（test/run-disp.ps1 的 hosttest_mpo）。
// 本头不包含 rk3588gpu.h、ntddk.h，可被主机自测直接包含。
#pragma once

#include "dispout_regs.h"   // uint32_t、RKG_DISP_PORT_COUNT、窗口编号、槽与混合器的常量

// 显示源的个数，与 dispout.h 的 RKG_DISP_SRC_COUNT、dispout_calc.c 的 RKG_DISP_MPO_SRC_COUNT 一致
// （本头不包含 dispout.h，照那两处的做法写一份常量）。
#define RKG_DISP_MPO_SRC_COUNT  2u

// ---- 池的输入 -------------------------------------------------------------------------------------------------------
// 七个值全部是调用方读到的寄存器现值或开关，函数不访问硬件、不改任何寄存器：
//   LayerSel = OVL_LAYER_SEL（0x604）整字现值，PortSel = OVL_PORT_SEL（0x608）整字现值；
//   Port 是本口：RKG_DISP_PORT0 第一个口（VP2）、RKG_DISP_PORT1 第二个口（VP1）；
//   DualTarget 非 0 表示本口扫的那个源同时接两个目标（复制），HwCursor 非 0 表示硬件光标占着本口的光标窗口
//   （ESMART3、ESMART1；光标窗口在本口最上面一格，不在任何一张布局里，只防布局表被改错），
//   Mpo 是注册表开关（0 = 不启用叠加平面）；
//   DeskCluster 是注册表开关 DeskCluster 的位掩码原值（位定义见 dispout_regs.h 的 RKG_DISP_DESK_CL_*）；
//   DeskWin 是本口"当前桌面窗口"的记录（RKG_DISP.Desk.DeskWin[Port]，RKG_DISP_WIN_*，0 = 没有记录）。
//   池按 DeskWin 算：bit0 = 1 时第一个口的桌面记录在接管成功之后才换成 CLUSTER2，
//   记录是唯一的事实；没有记录时（调用方不填 DeskWin）退回按 bit1 推导第二个口，再退回缺省布局。
//   PortSel 的集群 0 归属字段（`cluster0_sel_port`，bit16 起 2 位）决定第二个口有几格：归 VP0 时 CLUSTER0 不能进池，
//   第二个口只剩一格叠加窗口；归第二个口时它是第二个口最底那一格，第二个口四格、三个窗口。
typedef struct _RKG_DISP_MPO_POOL_IN {
  uint32_t LayerSel;
  uint32_t PortSel;
  uint32_t Port;
  uint32_t DualTarget;
  uint32_t HwCursor;
  uint32_t Mpo;
  uint32_t DeskCluster;
  uint32_t DeskWin;
} RKG_DISP_MPO_POOL_IN, *PRKG_DISP_MPO_POOL_IN;

// ---- 池里的一项窗口 -------------------------------------------------------------------------------------------------
// 桌面与叠加各占一项。值都是算出来的，不读回硬件；写表归叠加窗口写表（RkgDispCalcMpoWindowWrites 等）。
//   Off      = 窗口寄存器块在 VOP2 窗内的偏移（ESMART0 0x1800 … ESMART3 0x1E00）；
//   Slot     = 窗口在本口槽区间里的槽号；
//   MixerOff = 该窗口混合器的第一个 Alpha 寄存器 = 0x650 + 混合器号 × 0x10；窗口在本口首槽时记 0（不经混合器）；
//   Bus      = AXI 总线号（0 可读可写，1 只读）；
//   YrgbId / UvId = 本窗口在 CTRL1 里要写的两个读通道号。
typedef struct _RKG_DISP_MPO_WIN {
  uint32_t Win;
  uint32_t Off;
  uint32_t LayerSelId;
  uint32_t Slot;
  uint32_t MixerOff;
  uint32_t Bus;
  uint32_t YrgbId;
  uint32_t UvId;
} RKG_DISP_MPO_WIN, *PRKG_DISP_MPO_WIN;

// ---- 本口池的结论 ---------------------------------------------------------------------------------------------------
// 前两个都能用来报平面（Planes 分别为 2～RKG_DISP_MPO_MAX_PLANES 与 1），只有 RKG_DISP_MPO_POOL_OFF 时本口一个叠加平面都不报。
#define RKG_DISP_MPO_POOL_OK       0u   // 桌面与叠加都可用，Planes 为 2～RKG_DISP_MPO_MAX_PLANES（只有一个叠加窗口可用时为 2）
#define RKG_DISP_MPO_POOL_DESKTOP  1u   // 只有桌面可用，Planes = 1（复制模式的第二个口、桌面不在布局表里）
#define RKG_DISP_MPO_POOL_OFF      2u   // 本口不可用，Planes = 0

// ---- 结论的原因（日志与诊断用） -------------------------------------------------------------------------------------
// 同一个原因只写第一次、之后只计数，由调用方做。固定英文名见 RkgDispCalcMpoPoolName。
// 原因里带窗口名的两条在日志里再写窗口偏移、槽区间与归属字段原值，值取自输出结构。
#define RKG_DISP_MPO_R_OK          0u   // 没有拒绝
#define RKG_DISP_MPO_R_PARAM       1u   // 入参或输出为空，或窗口编号不在窗口表里
#define RKG_DISP_MPO_R_SWITCH      2u   // 开关 Mpo 为 0
#define RKG_DISP_MPO_R_PORT        3u   // 端口号越界
#define RKG_DISP_MPO_R_DUAL_TARGET 4u   // 源接两个目标：第二个口只报桌面一个平面（叠加窗口归第一个口）
#define RKG_DISP_MPO_R_DESK_OWNER  5u   // 桌面窗口的归属字段不是本口
#define RKG_DISP_MPO_R_DESK_SLOT   6u   // 桌面窗口不在本口的槽区间里
#define RKG_DISP_MPO_R_DESK_MIXER  7u   // 槽表推不出桌面窗口的混合器
#define RKG_DISP_MPO_R_OVER_OWNER  8u   // 叠加窗口的归属字段不是本口
#define RKG_DISP_MPO_R_OVER_SLOT   9u   // 叠加窗口不在本口的槽区间里
#define RKG_DISP_MPO_R_OVER_ORDER  10u  // 叠加窗口的槽不低于桌面窗口的槽（层 0 在最上）
#define RKG_DISP_MPO_R_OVER_MIXER  11u  // 槽表推不出叠加窗口的混合器
#define RKG_DISP_MPO_R_CURSOR      12u  // 布局的第一个叠加格是本口的光标窗口而硬件光标开着（只防布局表被改错）
// 第二个叠加平面的三条判据失败：第一个叠加平面照报（Planes = 2），State 仍是 OK。
#define RKG_DISP_MPO_R_OVER2_OWNER 13u  // 第二个叠加窗口的归属字段不是本口
#define RKG_DISP_MPO_R_OVER2_SLOT  14u  // 第二个叠加窗口不在本口的槽区间里
#define RKG_DISP_MPO_R_OVER2_ORDER 15u  // 第二个叠加窗口的槽不低于第一个叠加窗口的槽
#define RKG_DISP_MPO_R_OVER2_MIXER 16u  // 槽表推不出第二个叠加窗口的混合器
// 布局本身没有第二个叠加窗口（CLUSTER0 归 VP0 时的第二个口：本口区间是槽 1～3，槽 1 已是叠加窗口、也是本口首槽，
// 没有第二格）：Planes = 2、State 是 OK。CLUSTER0 归第二个口时它的布局有四格，这一条不出现。
#define RKG_DISP_MPO_R_NO_OVER2    17u

// ---- 本口池的输出 ---------------------------------------------------------------------------------------------------
//   State / Reason / Planes 见上两节；
//   Owner = 判过的窗口在 OVL_PORT_SEL 里的归属字段原值（窗口所属的 VP 号），成功时是叠加窗口的值；
//   FirstSlot / LastSlot = 本口的槽区间（从寄存器现算，归属判断之前填好；端口号越界时不填）；
//   池不可用时 Desktop 与 Overlay、Overlay2 全 0；Overlay2 只在本口有三平面布局时非 0
//   （第一个口：ESMART2 桌面的 CLUSTER2、CLUSTER2 桌面的 ESMART2；第二个口：CLUSTER0 归它时 ESMART0 桌面的
//   CLUSTER0、CLUSTER1 桌面的 ESMART0）。
typedef struct _RKG_DISP_MPO_POOL {
  uint32_t Port;
  uint32_t Vp;
  uint32_t State;
  uint32_t Reason;
  uint32_t Owner;
  uint32_t FirstSlot;
  uint32_t LastSlot;
  uint32_t Planes;
  RKG_DISP_MPO_WIN Desktop;
  RKG_DISP_MPO_WIN Overlay;
  RKG_DISP_MPO_WIN Overlay2;
} RKG_DISP_MPO_POOL, *PRKG_DISP_MPO_POOL;

// 本口池的规划。返回 RKG_DISP_MPO_POOL_*；Out 一定填好（State、Reason、Planes 与桌面、两个叠加窗口）。
// 只算不写：窗口的启用与撤回归调用方（启用前的核对与写表见本文件"启用的三条核对与三笔读改写"一节）。判据只有三条
// （窗口归属 = 本口的 VP、槽在本口区间里、层号大的叠加窗口在层号小的之下，层 0 的桌面在最上），所以层序与归属读到
// 别的布局时（例如 Linux 会话里的 0x75643120 / 0xE4E47531）本口回不可用并带原因。
uint32_t RkgDispCalcMpoPool(const RKG_DISP_MPO_POOL_IN *In, RKG_DISP_MPO_POOL *Out);

// ---- 本口的层序计划 -------------------------------------------------------------------------------------------------
// WDK 的层号规则是层 0 在最上（"The top plane (in the z-direction) has index zero. The planes' index values must be
// sequential from top to bottom."）[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/
// ns-d3dkmddi-_dxgk_multiplane_overlay_plane3.md:55-57]。每口的槽区间自上而下排成：光标窗口（最上面一格）、承载层 0
// 的桌面窗口、层 1 的叠加窗口、层 2 的叠加窗口（布局见 dispout_mpo_calc.c 的布局表）。本函数从两个层序寄存器最后写入
// 的值算出本口要写的 OVL_LAYER_SEL：只改本口槽区间里的格，别的口的格逐位不变；窗口挪到目标槽时，目标槽上现有的窗口
// 换到被挪窗口腾出的槽（与 Linux rk3568_vop2_setup_layer_mixer 相同）。port mux 与归属不改，布局里的窗口必须都已在本口槽区间里。
// 层序在接管、换窗与绑桌面时写定，不随叠加层开关与每帧翻页改写（OVL_LAYER_SEL 两个口共用，改写要等别的口上一次的
// 层序生效，不适合在 DIRQL 的翻页里做）。
#define RKG_DISP_MPO_ORDER_MAX  4u        // 光标、桌面、层 1、层 2

typedef struct _RKG_DISP_MPO_ORDER_IN {
  uint32_t LayerSel;      // OVL_LAYER_SEL 最后写入的值（RkgDispVop2OvlRead）
  uint32_t PortSel;       // OVL_PORT_SEL 最后写入的值
  uint32_t Port;          // RKG_DISP_PORT0 / RKG_DISP_PORT1
  uint32_t DeskWin;       // 本口要用的桌面窗口（0 = 按 DeskCluster 与缺省推）
  uint32_t DeskCluster;   // 注册表开关 DeskCluster 的原值（DeskWin 为 0 时用）
} RKG_DISP_MPO_ORDER_IN, *PRKG_DISP_MPO_ORDER_IN;

#define RKG_DISP_MPO_ORD_OK           0u
#define RKG_DISP_MPO_ORD_PARAM        1u   // 入参为空、端口越界，或布局里的窗口不在窗口表里
#define RKG_DISP_MPO_ORD_RANGE        2u   // OVL_PORT_SEL 的 port mux 给不出本口的槽区间
#define RKG_DISP_MPO_ORD_FULL         3u   // 本口的槽少于布局要的格数
#define RKG_DISP_MPO_ORD_NOT_IN_RANGE 4u   // 布局里有窗口不在本口的槽区间里（BadWin 是哪一个）

typedef struct _RKG_DISP_MPO_ORDER {
  uint32_t Result;                          // RKG_DISP_MPO_ORD_*
  uint32_t NewLayerSel;                     // 要写的 OVL_LAYER_SEL；不成功时等于入参
  uint32_t Changed;                         // 1 = 与入参不同，要写
  uint32_t DeskWin;                         // 按记录与开关推出来的桌面窗口
  uint32_t FirstSlot;
  uint32_t LastSlot;
  uint32_t Count;                           // 排进去的格数（3 或 4）
  uint32_t Win[RKG_DISP_MPO_ORDER_MAX];     // 自上而下：光标、桌面、层 1、层 2
  uint32_t Slot[RKG_DISP_MPO_ORDER_MAX];    // 各自的槽
  uint32_t BadWin;                          // 失败时是哪个窗口
} RKG_DISP_MPO_ORDER, *PRKG_DISP_MPO_ORDER;

uint32_t RkgDispCalcMpoLayerOrder(const RKG_DISP_MPO_ORDER_IN *In, RKG_DISP_MPO_ORDER *Out);
const char *RkgDispCalcMpoLayerOrderName(uint32_t Result);

// ---- 混合槽划分与 CLUSTER0 的归属（目标 2 进出已提交拓扑时） ---------------------------------------------------------
// 目标 2（DP）用 VP0 与 CLUSTER0，VP0 至少要一个混合槽。两个方向都由同一次调用算出：
//   目标 2 在已提交拓扑：VP0 槽 0（CLUSTER0）、VP1 槽 1～3（CLUSTER1、ESMART0、ESMART1）、VP2 槽 4～7
//     （CLUSTER2、CLUSTER3、ESMART2、ESMART3），CLUSTER0 归 VP0。层序里 CLUSTER0 放到槽 0；它已在槽 0 时层序不变
//     （本机两个实测层序都已在槽 0），不在时与槽 0 的窗口对调，做法同厂商内核的层序写法；层序里根本没有 CLUSTER0 时
//     层序不动，只写 port mux 与归属，由调用方写一行日志。
//   目标 2 不在：VP0 没有槽（mux 8）、VP1 槽 0～3、VP2 槽 4～7，CLUSTER0 归第二个口作它的第二个叠加窗口；层序按
//     第二个口当前桌面的四格布局排（与 RkgDispCalcMpoLayerOrder 同一套规则），槽区间取新写的 port mux。
// port mux 按厂商内核的编码写"到本 VP 为止累计的层数减 1"：VP0 0、VP1 3、VP2 7，RK3588 的 VP3 固定 7。两个方向只有
// VP0 的 mux 与 CLUSTER0 的归属字段不同（OVL_PORT_SEL 差 0x00010008），其余位逐位保持入参的值；VP1 的 mux 两种都是 3，
// 第二个口的背景延迟因此不变。目标 2 在不在已提交拓扑由入参 NoTopology 给出；开关 DpPort 为 0 表示目标 2 永不进拓扑，
// 同样按"不在"算。
typedef struct _RKG_DISP_MPO_SPLIT_IN {
  uint32_t LayerSel;      // OVL_LAYER_SEL 最后写入的值（RkgDispVop2OvlRead）
  uint32_t PortSel;       // OVL_PORT_SEL 最后写入的值
  uint32_t NoTopology;    // 1 = 目标 2 不在已提交拓扑（调用方按已提交拓扑判，见 DPA-OUT-TGT）
  uint32_t DpPort;        // 注册表开关 DpPort 的原值；0 = 目标 2 永不进拓扑，按 NoTopology 为 1 处理
  uint32_t DeskWin;       // 第二个口"当前桌面窗口"的记录（RKG_DISP.Desk.DeskWin[1]，0 = 没有记录）
  uint32_t DeskCluster;   // 注册表开关 DeskCluster 的原值（DeskWin 为 0 时用）
} RKG_DISP_MPO_SPLIT_IN, *PRKG_DISP_MPO_SPLIT_IN;

typedef struct _RKG_DISP_MPO_SLOT_SPLIT {
  uint32_t NewLayerSel;     // 要写的 OVL_LAYER_SEL
  uint32_t NewPortSel;      // 要写的 OVL_PORT_SEL
  uint32_t Changed;         // 1 = 两笔里至少一笔与入参不同，要写
  uint32_t Vp0Mux;          // 入参里 VP0 的 port mux；目标 2 在拓扑时不是 8 表示固件已把层放在 VP0 上，划分会覆盖它
  uint32_t OrderMissing;    // 1 = 层序里没有 CLUSTER0：层序不动，只有 port mux 与归属要写（只在目标 2 在拓扑时）
  uint32_t OrderResult;     // 层序那一步的结果（RKG_DISP_MPO_ORD_*）：不是 OK 时层序一格不改，调用方写一行 W
  uint32_t NoTopology;      // 1 = 这次按"目标 2 不在"算（入参 NoTopology 或 DpPort 为 0），0 = 按"在"
} RKG_DISP_MPO_SLOT_SPLIT, *PRKG_DISP_MPO_SLOT_SPLIT;

// 返回 1 = Out 填好（两个方向的四个值都可能与入参不同）；返回 0 = 不写（入参或输出为空，或窗口表里没有 CLUSTER0），
// Out 等于入参。VP0 的 mux 与"层序里没有 CLUSTER0"都与回值无关地填进 Out：前者不是 8 时划分覆盖了固件放在 VP0 上的层，
// 后者为 1 时层序不动；两处都由调用方写日志，不在本函数里静默处理。
// 纯函数：入参是两个共享寄存器最后写入的值（RkgDispVop2OvlRead）、目标 2 在不在已提交拓扑、开关 DpPort 与第二个口的
// 桌面记录，不读硬件。
uint32_t RkgDispCalcMpoSlotSplit(const RKG_DISP_MPO_SPLIT_IN *In, RKG_DISP_MPO_SLOT_SPLIT *Out);

// ---- 池按哪两笔算（qai 的回答） -------------------------------------------------------------------------------------
// 目标 2 不在已提交拓扑时，池按划分函数算出的两笔算（VP0 没有槽、CLUSTER0 归第二个口），不按寄存器现值算：答案进
// 适配器的硬件事实，用户态在打开适配器时读一次，之后拓扑可以变（复制与扩展互换），同一个答案要在设备的整个生命期里
// 不随拓扑变。目标 2 进拓扑时第二个口的第一层叠加不再是 Cluster 窗口（CLUSTER0 回去作目标 2 的桌面），AFBC 应用
// 缓冲在第二个口由核对拒绝、dwm 合成，呈现在两种回答下相同（都是合成），所以按"不在"回答不会多付代价。
// 入参用划分的入参：两个寄存器现值作底；NoTopology 为 1（目标 2 不在已提交拓扑）时两笔取划分的结果，为 0 时原样，
// 能力查询、核对与翻页按现值算。为 0 时开关 DpPort 不参与：DpPort 为 0 的那块开发板启动写的就是"不在"的两笔（设计
// 判断第 5 条），按现值算得到同一个池，而按现值算才跟得上硬件的实际状态。
typedef struct _RKG_DISP_MPO_POOL_REGS {
  uint32_t LayerSel;      // 池按它算的 OVL_LAYER_SEL
  uint32_t PortSel;       // 池按它算的 OVL_PORT_SEL
  uint32_t NoTopology;    // 1 = 两笔是按"目标 2 不在已提交拓扑"算出来的，0 = 入参原样
  uint32_t OrderResult;   // NoTopology 为 1 时层序那一步的结果（RKG_DISP_MPO_ORD_*）
} RKG_DISP_MPO_POOL_REGS, *PRKG_DISP_MPO_POOL_REGS;

// 返回 1 = Out 填好；返回 0 = 入参或输出为空，或窗口表里没有 CLUSTER0（两笔按入参原样，不去猜）。纯函数，不读硬件。
uint32_t RkgDispCalcMpoPoolRegs(const RKG_DISP_MPO_SPLIT_IN *In, RKG_DISP_MPO_POOL_REGS *Out);

// 窗口的类别：1 = CLUSTER0～3（Cluster 块，线性与 AFBC），0 = ESMART0～3。池、核对、翻页与完成上报都按它
// 分开两种窗口的寄存器口径（缩放上限 4/8、翻转只在 Esmart、MST 与使能位的块内偏移）。（CLUSTER0 归 VP0 时不在
// 任何一张布局里，归第二个口时是它的第二个叠加窗口。）
uint32_t RkgDispCalcMpoWinIsCluster(uint32_t Win);

// 一个窗口的扫描地址（MST）与使能位寄存器在窗口块内的偏移，按类别给：Esmart 的 MST 在 +0x14、
// 使能位在 REGION0_CTRL（+0x10）bit0；Cluster 的 MST 在 +0x10、使能位在 WIN_CTRL0（+0x00）bit0。
// 返回 1 = 窗口是表里的（Esmart0～3 或 Cluster0～3），出参填好；返回 0 = 其它窗口。
uint32_t RkgDispCalcMpoWinRegs(uint32_t Win, uint32_t *MstOff, uint32_t *CtrlOff);

// 窗口的总线号与两个读通道号（池与桌面绑定共用同一张表）。返回 1 = 表里有这个窗口，三个出参填好；
// 返回 0 = 窗口不在表里（出参清 0）。桌面绑定用它取 Cluster 桌面的读通道号（CLUSTER1 6/7；目标 2 的 CLUSTER0 2/3），
// 池的窗口项也按它填。
uint32_t RkgDispCalcMpoWinIds(uint32_t Win, uint32_t *Bus, uint32_t *YrgbId, uint32_t *UvId);
// 窗口现在用着的两个读通道号（只读核对"同一条总线上开着的窗口不重号"用；要写的号只取上面那张表）：IdOff 回装着这两个号
// 的寄存器在窗口块内的偏移（Esmart 是 CTRL1，号在 [8:4]、[16:12]；Cluster 是 CTRL2，号在 [3:0]、[8:5]），LiveIds 从这个
// 寄存器的读数里取出两个号。返回 1 = 表里有这个窗口；返回 0 = 不在表里，出参清 0。
uint32_t RkgDispCalcMpoWinIdOff(uint32_t Win, uint32_t *IdOff);
uint32_t RkgDispCalcMpoWinLiveIds(uint32_t Win, uint32_t IdReg, uint32_t *YrgbId, uint32_t *UvId);

// 上面原因码的固定英文名（日志行用）。不认识的值返回 "unknown"。
const char *RkgDispCalcMpoPoolName(uint32_t Reason);

// =====================================================================================================================
// 源与端口的对应。源号与端口号不一定相同：开发板上两台显示器扩展时，第一个口由源 1 输入。
// 能力查询与核对拿到的是 VidPnSourceId，
// 要按 Tgt[].Feed 找源所在的口，不能把源号当端口号用。
// =====================================================================================================================
#define RKG_DISP_MPO_PORT_NONE  0xFFFFFFFFu

// 输入：Feed[t] = Tgt[t].Feed（RKG_DISP_FEED_NONE 表示没有路径）；
//       TargetMask = Src[Source].TargetMask，Feed 全不匹配时用它作为最后的处理。
typedef struct _RKG_DISP_MPO_SRC_PORT_IN {
  uint32_t Source;
  uint32_t Feed[RKG_DISP_PORT_COUNT];
  uint32_t TargetMask;
} RKG_DISP_MPO_SRC_PORT_IN, *PRKG_DISP_MPO_SRC_PORT_IN;

#define RKG_DISP_MPO_SRC_PORT_OK      0u   // 找到端口
#define RKG_DISP_MPO_SRC_PORT_SOURCE  1u   // 源号越界
#define RKG_DISP_MPO_SRC_PORT_NOPORT  2u   // 没有目标由这个源提供画面，TargetMask 也为空

typedef struct _RKG_DISP_MPO_SRC_PORT {
  uint32_t Port;      // 找到时是端口号，否则 RKG_DISP_MPO_PORT_NONE
  uint32_t Reason;    // RKG_DISP_MPO_SRC_PORT_*
  uint32_t FromFeed;  // 1 = 端口由 Tgt[].Feed 定（当前拓扑里这个源就输入这个口）；
                      // 0 = 只能按 Src[].TargetMask 推定，拓扑记录里没有这个源，端口可能已经过时
} RKG_DISP_MPO_SRC_PORT, *PRKG_DISP_MPO_SRC_PORT;

// 按 Tgt[].Feed 找源所在的口；复制时两个目标为同一个源提供画面，取第一个口。Feed 全不匹配时用 TargetMask 的第一个目标，
// 这一路的端口不算"当前拓扑说的"，出参 FromFeed 置 0。
uint32_t RkgDispCalcMpoSourcePort(const RKG_DISP_MPO_SRC_PORT_IN *In, RKG_DISP_MPO_SRC_PORT *Out);

// 上面原因码的固定英文名（日志行用）。不认识的值返回 "unknown"。
const char *RkgDispCalcMpoSourcePortName(uint32_t Reason);

// =====================================================================================================================
// Mpo 的三档（0、1、2 的语义）。定义之外的非 0 值按 1（按池）处理，启动日志仍写原值。
// =====================================================================================================================
#define RKG_DISP_MPO_MODE_OFF    0u   // 不报叠加平面，每源一个平面
#define RKG_DISP_MPO_MODE_POOL   1u   // 能力与核对都按本口的池
#define RKG_DISP_MPO_MODE_PROBE  2u   // 能力按池，核对只放行单平面；两个以上平面拒，原因写 "probe mode"
#define RKG_DISP_MPO_PROBE_REASON "probe mode"

// 开关取值归一成三档。
uint32_t RkgDispCalcMpoMode(uint32_t Mpo);

// 一档的平面数上限（PoolPlanes 是本口池的平面数，Mpo 0 时用不到）。
typedef struct _RKG_DISP_MPO_LIMITS {
  uint32_t CapsPlanes;    // 能力查询报的平面数
  uint32_t CheckPlanes;   // 核对放行的平面数
  uint32_t ProbeReject;   // 1 = 两个以上平面一律拒，原因 "probe mode"
} RKG_DISP_MPO_LIMITS, *PRKG_DISP_MPO_LIMITS;

void RkgDispCalcMpoLimits(uint32_t Mode, uint32_t PoolPlanes, RKG_DISP_MPO_LIMITS *Out);

// DeskCluster 没写在注册表里时的取值，跟着 Mpo 的档走：按池（Mpo = 1）时两位都开，其余（0 与探查档 2）为 0。
// 系统给窗口程序做叠加要每口 3 个平面，2 个平面时从不尝试（开发板实测）；每口 3 个平面要两个口的桌面都放在 Cluster 上，
// 叠加窗口才凑得出两个。探查档只放行单平面，用不上第三个平面，不必换窗。注册表里写了 DeskCluster 时按写的值，不经这里。
uint32_t RkgDispCalcDeskClusterDefault(uint32_t Mpo);

// 适配器能力（DXGK_DRIVERCAPS）里多平面叠加的两项 [SDK: d3dkmddi.h 的 SupportMultiPlaneOverlay、MaxOverlayPlanes]。
//   Support：报不报 SupportMultiPlaneOverlay；报了才置 MpoCapsOn（完成上报改带 PresentId 的类型）。
//   MaxPlanes：MaxOverlayPlanes，含桌面那一层，与能力查询的 MaxPlanes 同口径 [SDK: d3dkmddi.h 的 DXGKARG_GETMULTIPLANEOVERLAYCAPS.MaxPlanes]。
//   Reason：下面三种之一，日志写出来。
#define RKG_DISP_MPO_DC_OFF      0u   // 不报：Mpo 0 或两个口的池都不到两个平面，接口级别低于 3.2
#define RKG_DISP_MPO_DC_POOL     1u   // 按池报：Mpo 非 0、至少一个口的池有两个平面，MaxPlanes 取两个口的较大值
#define RKG_DISP_MPO_DC_PRIMARY  2u   // 只报桌面一个平面：接口 3.2 起 dwm 的输出路径（DDisplay）只用第 3 版多平面入口
typedef struct _RKG_DISP_MPO_DRVCAPS {
  uint32_t Support;
  uint32_t MaxPlanes;
  uint32_t Reason;
} RKG_DISP_MPO_DRVCAPS, *PRKG_DISP_MPO_DRVCAPS;

// DdiLevel 是 RKG_DDI_LEVEL（30、32 等），Mpo 是开关原值，PoolPort0/PoolPort1 是两个口池的平面数（开关 0 时为 0）。
// 接口 3.2 起 dwm 经 DDisplay 建输出，先核对单平面、再经第 3 版入口翻页；适配器没报 SupportMultiPlaneOverlay 时
// dxgkrnl 不调驱动的核对、直接回不支持，dwm 拆掉输出、只送平面关闭，桌面全黑（开发板 3.2 包实测）。所以 3.2 起
// 不论开关都报，池不够两个平面时只报桌面一个平面，核对与翻页仍按开关的档放行。回 Out->Support。
uint32_t RkgDispCalcMpoDriverCaps(uint32_t DdiLevel, uint32_t Mpo, uint32_t PoolPort0, uint32_t PoolPort1,
                                  RKG_DISP_MPO_DRVCAPS *Out);

// 第 3 版核对里一项合成后参数（DXGK_MULTIPLANE_OVERLAY_POST_COMPOSITION [SDK: d3dkmddi.h 的同名结构]）是不是恒等：
// 不翻转（Flags.Value = 0）、不旋转（Rotation 是 IDENTITY 或未定的 0）、源矩形等于目标矩形且从 (0,0) 起；
// ModeWidth 与 ModeHeight 都非 0 时还要求矩形正好是整幅模式。恒等的合成后参数等于没给，按单平面那条路放行；
// 不恒等（缩放、平移、翻转、旋转）的一项交给下面的折算判定（RkgDispCalcMpoPostCompJudge 与核对）。返回 1 = 恒等。
typedef struct _RKG_DISP_MPO_POSTCOMP_IN {
  uint32_t Flags;         // DXGK_MULTIPLANE_OVERLAY_POST_COMPOSITION_FLAGS.Value
  int32_t  SrcLeft;
  int32_t  SrcTop;
  int32_t  SrcRight;
  int32_t  SrcBottom;
  int32_t  DstLeft;
  int32_t  DstTop;
  int32_t  DstRight;
  int32_t  DstBottom;
  uint32_t Rotation;      // D3DDDI_ROTATION
  uint32_t ModeWidth;     // 本源的模式；0 = 不知道，不比尺寸
  uint32_t ModeHeight;
} RKG_DISP_MPO_POSTCOMP_IN, *PRKG_DISP_MPO_POSTCOMP_IN;

uint32_t RkgDispCalcMpoPostCompIdentity(const RKG_DISP_MPO_POSTCOMP_IN *In);

// ---- 合成后参数折算进各平面 ----------------------------------------------------------------------------------------
// 语义按 SDK："SrcRect: Contains the source rect of the virtual mode"，"DstRect: Contains the destination rect of the
// virtual mode"，"the destination rectangle indicates how the virtual mode maps to the physical mode"
// [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgk_multiplane_overlay_post_composition.md]。
// 各平面的目标矩形 D 是虚拟模式（源矩形 S）里的坐标，合成之后整幅从 S 映到源模式里的 T。本驱动没有整幅的缩放器，
// 把这一映射并进每个平面的目标矩形（折算），平面的源矩形不变，合并倍率由窗口按源矩形与折算后的目标矩形算：
//   D′.left = T.left + floor((D.left − S.left) × T 宽 ÷ S 宽)，right 用同一算式；top、bottom 用高。
// 四条边用同一个映射：S 正好映到 T，相邻两个平面的公共边映到同一列（行），不会出现缝或重叠。

// 一项合成后参数本身能不能折算。判序与原因码：
//   PARAM    入参为空；
//   FLIP     Flags 非 0：整幅翻转要每个平面各自镜像并换位置，Esmart 只有垂直镜像、线性 Cluster 没有镜像；
//   ROTATION Rotation 不是 IDENTITY（1）也不是未定的 0：线性窗口没有旋转；
//   SRC_EMPTY / DST_EMPTY  S 或 T 的宽或高不为正；
//   DST_MODE T 越出本源的模式（ModeWidth、ModeHeight 都非 0 时才比；呈现路径上内核已判过，核对路径原样转来）；
//   SHRINK   T 比 S 窄或矮：能力查询报的缩小倍率是 1.0；
//   STRETCH  T 宽 ÷ S 宽或 T 高 ÷ S 高超过 4.0：能力查询报的放大倍率是 4.0（Cluster 窗口的上限）。
// 两个倍率按 1/1000 向下取整给出（ScaleXMilli、ScaleYMilli），日志与拒绝的取值用它。
#define RKG_DISP_MPO_PCJ_OK         0u
#define RKG_DISP_MPO_PCJ_PARAM      1u
#define RKG_DISP_MPO_PCJ_FLIP       2u
#define RKG_DISP_MPO_PCJ_ROTATION   3u
#define RKG_DISP_MPO_PCJ_SRC_EMPTY  4u
#define RKG_DISP_MPO_PCJ_DST_EMPTY  5u
#define RKG_DISP_MPO_PCJ_DST_MODE   6u
#define RKG_DISP_MPO_PCJ_SHRINK     7u
#define RKG_DISP_MPO_PCJ_STRETCH    8u

#define RKG_DISP_MPO_PC_STRETCH_MAX 4u   // 能力查询报的放大倍率 4.0（RKG_DISP_MPO_STRETCH_4_BITS）

typedef struct _RKG_DISP_MPO_POSTCOMP_JUDGE {
  uint32_t Result;        // RKG_DISP_MPO_PCJ_*
  uint32_t Value;         // 不能折算时的取值：翻转位、旋转、越界或为空的那条边、倍率（1/1000）
  uint32_t ScaleXMilli;   // T 宽 ÷ S 宽 × 1000，向下取整；S 或 T 为空时 0
  uint32_t ScaleYMilli;   // T 高 ÷ S 高 × 1000
} RKG_DISP_MPO_POSTCOMP_JUDGE;

// 回 Result（与 Out->Result 相同）；Out 为空时返回 RKG_DISP_MPO_PCJ_PARAM。
uint32_t RkgDispCalcMpoPostCompJudge(const RKG_DISP_MPO_POSTCOMP_IN *In, RKG_DISP_MPO_POSTCOMP_JUDGE *Out);
// 原因码的英文说明（核对的拒绝行接在行尾）。不认识的值返回 "unknown"。
const char *RkgDispCalcMpoPostCompJudgeName(uint32_t Result);
// 把虚拟模式里的一个坐标映到源模式：Vertical 为 0 映横坐标（用 S、T 的左边与宽），非 0 映纵坐标（上边与高）。
// 回映射后的坐标；S 在该方向上为空时原样返回 V。向下取整对负数同样成立（-0.5 取 -1），以免相邻边错开。
int32_t RkgDispCalcMpoPostCompMap(const RKG_DISP_MPO_POSTCOMP_IN *In, int32_t V, uint32_t Vertical);

// 开关 PostComp 的有效值，以及它与三处对外行为的对应：类型 16 应答的 VirtualModeSupport 位、是否安装
// DxgkDdiGetPostCompositionCaps、系统取到的合成后放大与缩小倍率。三处都读这一份结果，所以不会一处开、一处关。
//   有效值为 1 的条件：注册表写了值且恰为 1；显示 DDI 挂着；至少有一个视频输出子设备，且每个子设备的 ChildUid
//   高 8 位为 0。最后一条是系统的要求：声明了 VirtualModeSupport 而有子设备号不满足时，适配器初始化失败
//   （0xC0000059）。
//   有效值为 1：VirtualMode 1，InstallDdi 1，放大 4.0（Cluster 窗口的放大上限），缩小 1.0（核对拒绝一切缩小）。
//   有效值为 0：VirtualMode 0，InstallDdi 0，两个倍率都是 1.0（没安装 DDI 时系统替驱动返回的值）。
// 倍率按 IEEE 754 单精度位型存放，理由同 RKG_DISP_MPO_CAPS。
#define RKG_DISP_MPO_PC_ON          0u   // 有效值 1
#define RKG_DISP_MPO_PC_SWITCH      1u   // 开关没写，或写的不是 1：有效值 0
#define RKG_DISP_MPO_PC_NO_DISPLAY  2u   // 开关为 1 而显示 DDI 没挂：有效值 0
#define RKG_DISP_MPO_PC_NO_CHILD    3u   // 开关为 1 而没有给出视频输出子设备，无法核对子设备号：有效值 0
#define RKG_DISP_MPO_PC_CHILD_UID   4u   // 开关为 1 而有子设备的 ChildUid 高 8 位不为 0：有效值 0

#define RKG_DISP_MPO_PC_UID_HIGH_MASK  0xFF000000u   // 系统核对的 ChildUid 位（dxgkrnl 的 DxgkDWCloneCheckTargetID）

typedef struct _RKG_DISP_MPO_POSTCOMP_SWITCH {
  uint32_t Raw;             // 开关的原值：注册表写了时是写的值，否则是 RKG_DISP_DEF_POST_COMP
  uint32_t Effective;       // 有效值，0 或 1
  uint32_t VirtualMode;     // 类型 16 应答的 VirtualModeSupport 位
  uint32_t InstallDdi;      // 非 0 = 安装 DxgkDdiGetPostCompositionCaps
  uint32_t MaxStretchBits;  // 系统取到的合成后放大倍率（float 位型）
  uint32_t MaxShrinkBits;   // 系统取到的合成后缩小倍率（float 位型）
  uint32_t Why;             // RKG_DISP_MPO_PC_*
  uint32_t BadIndex;        // Why 为 CHILD_UID 时：第一个不满足的子设备在表里的下标
  uint32_t BadUid;          // Why 为 CHILD_UID 时：它的 ChildUid
} RKG_DISP_MPO_POSTCOMP_SWITCH;

// FromRegistry 非 0 表示注册表写了值，Value 是写的值；GpuDisplay 非 0 表示显示 DDI 挂着；ChildUids 是全部可能
// 上报的视频输出子设备的 ChildUid，共 ChildCount 个。回有效值（与 Out->Effective 相同）；Out 为空时返回 0。
uint32_t RkgDispCalcMpoPostCompSwitch(uint32_t FromRegistry, uint32_t Value, uint32_t GpuDisplay,
                                      const uint32_t *ChildUids, uint32_t ChildCount,
                                      RKG_DISP_MPO_POSTCOMP_SWITCH *Out);
// 原因码的英文说明，写进启动日志。
const char *RkgDispCalcMpoPostCompWhyName(uint32_t Why);

// =====================================================================================================================
// 每源的能力。字段与 SDK 的 DXGKARG_GETMULTIPLANEOVERLAYCAPS 一一对应 [SDK: d3dkmddi.h 的同名结构]：
//   MaxPlanes 含桌面那一层，MaxRgbPlanes 是能用叠加的 RGB 平面数，MaxYuvPlanes 是能用叠加的 YUV 平面数
//   （池里的叠加窗口有几个 Esmart 就有几个；见 RkgDispCalcMpoYuvPlanes），
//   Caps 是 DXGK_MULTIPLANEOVERLAYCAPS 的 Value，两个倍率是 float。
// 纯头里不放 float：内核不用浮点，两个倍率按 IEEE 754 单精度位型存成 uint32_t，调用方原样写进 float 出参。
//   8.0 = 0x41000000：符号 0、指数 0x82（2^3+127）、尾数 0；
//   1.0 = 0x3F800000：符号 0、指数 0x7F（2^0+127）、尾数 0。
// 拉伸 8.0 是 Esmart 缩放器的上限 [EXT-VOP]。缩小报 1.0 是本驱动的限制，不是硬件上限：Esmart 硬件能缩到 1/8，
// 但核对不放行降采样，所以缩小倍率报 1.0。倍率是每源一项出参，池里同时有 Cluster 与 Esmart 叠加窗口时
// （第一个口 CLUSTER2 桌面的布局）仍报 8.0；核对按平面的窗口类别收紧（Cluster 平面 4 倍，见 check3 一节）。
#define RKG_DISP_MPO_MAX_PLANES      3u            // 每口最多三个平面（桌面加两个叠加）
#define RKG_DISP_MPO_STRETCH_8_BITS  0x41000000u   // float 8.0
#define RKG_DISP_MPO_STRETCH_4_BITS  0x40800000u   // float 4.0（Cluster 缩放器的上限，核对用）
#define RKG_DISP_MPO_SHRINK_1_BITS   0x3F800000u   // float 1.0

// 能力位的位型照 DXGK_MULTIPLANEOVERLAYCAPS [SDK: d3dkmddi.h DXGK_MULTIPLANEOVERLAYCAPS]。本驱动只报五位：
//   垂直翻转（Esmart 的 CTRL1 bit31）、拉伸 RGB、拉伸 YUV、双线性滤波、高于双线性的滤波；
// 旋转与水平翻转的位在 Cluster 的 AFBC 解码寄存器里，线性平面用不上；拉伸 YUV 只在池里有 Esmart 叠加窗口时报
// （Esmart 缩放器的色度一组能放大，见 RkgDispCalcMpoYuvWrites）[EXT-VOP]。
// 高于双线性的滤波与双线性一起报：能缩放的平面两种滤波都要支持
// [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/
//   multiplane-overlay-hardware-requirements.md:23]。硬件两种窗口都有更高一档：Esmart 的 `SCL_CTRL` 放大滤波第 2 档
// 是双三次 [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:15248-15410]，Cluster 的横向放大由硬件固定双三次
// [参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:6047-6050]；写表按拉伸质量 2（`HIGH`，"硬件支持的
// 最高档" [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/
//   ne-d3dkmddi-_dxgk_multiplane_overlay_stretch_quality.md:55-61]）选双三次的也只有横向放大；两个能力位的含义见
// [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/
//   ns-d3dkmddi-_dxgk_multiplaneoverlaycaps.md:83-89]。
#define RKG_DISP_MPO_CAP_ROTATION     0x0001u   // 任意旋转
#define RKG_DISP_MPO_CAP_VFLIP        0x0004u   // 垂直翻转
#define RKG_DISP_MPO_CAP_HFLIP        0x0008u   // 水平翻转
#define RKG_DISP_MPO_CAP_STRETCH_RGB  0x0010u   // 拉伸 RGB
#define RKG_DISP_MPO_CAP_STRETCH_YUV  0x0020u   // 拉伸 YUV
#define RKG_DISP_MPO_CAP_BILINEAR     0x0040u   // 双线性滤波
#define RKG_DISP_MPO_CAP_HIGH_FILTER  0x0080u   // 高于双线性的滤波
#define RKG_DISP_MPO_CAP_DEFAULT \
  (RKG_DISP_MPO_CAP_VFLIP | RKG_DISP_MPO_CAP_STRETCH_RGB | RKG_DISP_MPO_CAP_BILINEAR | RKG_DISP_MPO_CAP_HIGH_FILTER)

typedef struct _RKG_DISP_MPO_CAPS {
  uint32_t MaxPlanes;
  uint32_t MaxRgbPlanes;
  uint32_t MaxYuvPlanes;
  uint32_t Caps;            // DXGK_MULTIPLANEOVERLAYCAPS 的 Value
  uint32_t MaxStretchBits;  // float 的位型，不是倍数
  uint32_t MaxShrinkBits;   // 同上
} RKG_DISP_MPO_CAPS, *PRKG_DISP_MPO_CAPS;

// 本源的平面数（含桌面，来自 RkgDispCalcMpoPool 的 Planes；开关 `Mpo` 为 0 时传 1）、本口桌面窗口的编号
// （RKG_DISP_WIN_*；求不到口时传 0）与池里能放 YUV 的叠加平面数（RkgDispCalcMpoYuvPlanes，开关 0 时传 0）填一份能力。
// 返回 1 = 填好；返回 0 = 输出为空或平面数超过 RKG_DISP_MPO_MAX_PLANES（此时输出全 0）。
// 平面数为 0 时输出全 0（池不可用，一个叠加平面也不报）。
// 平面数为 1 时只有层 0：层 0 可以只扫分配中的一块并放大（几何与翻页共用 RkgDispCalcMpoLayer0Geom），
// 能力照报拉伸 RGB 与双线性（不报垂直翻转），放大倍率按本口桌面窗口的类别报——Cluster 4.0、Esmart 8.0；
// 端口未知（DeskWin 传 0）时照旧报 1.0。平面数 2～3 照旧报 8.0 与垂直翻转。
// MaxYuvPlanes 取 YuvPlanes（不超过平面数减 1）并在大于 0 时给能力位加拉伸 YUV；MaxPlanes 与 MaxRgbPlanes 不变
// （它们本来就把每个平面都算进去）。
uint32_t RkgDispCalcMpoCaps(uint32_t Planes, uint32_t DeskWin, uint32_t YuvPlanes, RKG_DISP_MPO_CAPS *Out);

// 池里能放 YUV 平面的叠加窗口数（Esmart 窗口的个数，0～2）：能力里的 MaxYuvPlanes 取它。
// 线性 YUV 只能进 Esmart（Y2R 与色度平面在 Esmart 窗口里），Cluster 窗口只有 AFBC 的 YUV，Windows 没有那种分配。
// Pool 为空或池不可用时返回 0。
uint32_t RkgDispCalcMpoYuvPlanes(const RKG_DISP_MPO_POOL *Pool);

// =====================================================================================================================
// 第 3 版核对的逐平面判。SDK 的 DXGK_MULTIPLANE_OVERLAY_PLANE3 与 DXGK_MULTIPLANE_OVERLAY_ATTRIBUTES3
// 里的字段按原值搬进下面的纯结构，枚举按整数存 [SDK: d3dkmddi.h 的这两个结构]。
// 失败时给出平面序号、字段码与取值，调用方按字段名写日志。判据与顺序 [DSP-MPO-CHECK]。
// 允许的枚举取值 [SDK: d3dkmddi.h 的 DXGK_MULTIPLANE_OVERLAY_FLAGS、DXGK_MULTIPLANE_OVERLAY_BLEND、
// DXGK_MULTIPLANE_OVERLAY_STRETCH_QUALITY；shared/d3dukmdt.h 的 D3DDDI_COLOR_SPACE_TYPE、D3DDDI_ROTATION]：
#define RKG_DISP_MPO_FMT_A8B8G8R8   32u   // 第三种格式；21、22 用 dispout_regs.h 的 RKG_DISP_FMT_A8R8G8B8、X8R8G8B8
#define RKG_DISP_MPO_ROT_IDENTITY   1u    // D3DDDI_ROTATION_IDENTITY；0 是未定
#define RKG_DISP_MPO_FLIP_VERTICAL  0x1u  // DXGK_MULTIPLANE_OVERLAY_FLAGS.VerticalFlip
#define RKG_DISP_MPO_BLEND_ALPHA    0x1u  // DXGK_MULTIPLANE_OVERLAY_BLEND.AlphaBlend；0 是不透明
#define RKG_DISP_MPO_CS_RGB_FULL_G22_P709 0u  // D3DDDI_COLOR_SPACE_RGB_FULL_G22_NONE_P709
#define RKG_DISP_MPO_SQ_BILINEAR    1u    // DXGK_MULTIPLANE_OVERLAY_STRETCH_QUALITY_BILINEAR
// SDR 白点。0 是系统给普通 SDR 平面的缺省取值，SDK 写明映射到 80 尼特，不是"没填"也不是非法
// [SDK: d3dkmddi.h DXGK_MULTIPLANE_OVERLAY_ATTRIBUTES3.SDRWhiteLevel]。1000 是本项目用户态驱动一直填的值，
// 照旧放行，免得自家的核对路径被拒。本驱动没有调 SDR 白的硬件路径，两个取值都不做亮度调整；别的值拒。
#define RKG_DISP_MPO_SDR_WHITE_UNSPECIFIED 0u
#define RKG_DISP_MPO_SDR_WHITE_DEFAULT 1000u
// 不缩放时 0、1、2 都放行（1:1 下滤波档位不影响像素）；缩放时收 1 与 2，按档位选滤波：2（HIGH）是"硬件支持的
// 最高档滤波" [SDK: d3dkmddi.h DXGK_MULTIPLANE_OVERLAY_STRETCH_QUALITY_HIGH]，写表按它扫——Esmart 窗口的横向放大
// 用双三次，Cluster 窗口的横向放大本来就由硬件固定双三次；竖向放大与两个缩小一律双线性。1 照旧双线性。
// 0 不在枚举里，缩放时仍拒。常量供单测与日志按名字引用
#define RKG_DISP_MPO_SQ_HIGH        2u    // DXGK_MULTIPLANE_OVERLAY_STRETCH_QUALITY_HIGH

// 一个平面。窗口由池按层号给出（层 0 = 桌面窗口，层 1、层 2 = 池里的两个叠加窗口），核对按这一次调用把层分到
// 池里的叠加窗口（RkgDispCalcMpoAssign），不按层号固定取。
typedef struct _RKG_DISP_MPO_PLANE_IN {
  uint32_t LayerIndex;    // DXGK_MULTIPLANE_OVERLAY_PLANE3.LayerIndex
  uint32_t Window;        // 这一平面要写的窗口（RKG_DISP_WIN_*）；核对按分派结果改写叠加层
  uint32_t Enabled;       // InputFlags.Enabled
  uint32_t Format;        // 分配格式，D3DDDIFMT_*（21、22、32 放行；31 只在 Cluster 加 AFBC 时放行；
                          // NV12、YUY2 只放行叠加层）
  uint32_t Layout;        // 分配布局：0 线性、1 AFBC（RKG_DISP_FLIP_ALLOC.Layout）
  uint32_t AllocWidth;    // 分配宽（像素）
  uint32_t AllocHeight;   // 分配高
  uint32_t Pitch;         // 分配行距（字节，RKG_DISP_FLIP_ALLOC.Pitch）：叠加层按它试算写表
  uint64_t ChromaOffset;  // 半平面 YUV 格式的色度平面在分配内的起点（RKG_DISP_FLIP_ALLOC.ChromaOffset）
  uint32_t SegScannable;  // 1 = 分配在可扫描段（RkgDispCalcMpoAllocScannable）；YUV 平面的分配必须在可扫描段
  uint32_t SegSet;        // 分配的段集合位图（RKG_DISP_FLIP_ALLOC.SegSet），YUV 平面不在可扫描段时日志写它
  int32_t  SrcLeft;
  int32_t  SrcTop;
  int32_t  SrcRight;
  int32_t  SrcBottom;     // PlaneAttributes.SrcRect，源分配内的像素坐标
  int32_t  DstLeft;
  int32_t  DstTop;
  int32_t  DstRight;
  int32_t  DstBottom;     // PlaneAttributes.DstRect，源模式内的像素坐标；左、上可为负，裁剪归写表
  int32_t  ClipLeft;      // PlaneAttributes.ClipRect，与 DstRect 同一坐标空间；全 0 表示没有附加裁剪
  int32_t  ClipTop;
  int32_t  ClipRight;
  int32_t  ClipBottom;
  uint32_t Rotation;      // D3DDDI_ROTATION
  uint32_t FlipFlags;     // DXGK_MULTIPLANE_OVERLAY_FLAGS.Value
  uint32_t Blend;         // DXGK_MULTIPLANE_OVERLAY_BLEND.Value
  uint32_t ColorSpace;    // D3DDDI_COLOR_SPACE_TYPE
  uint32_t StretchQuality; // DXGK_MULTIPLANE_OVERLAY_STRETCH_QUALITY
  uint32_t SdrWhiteLevel; // DXGK_MULTIPLANE_OVERLAY_ATTRIBUTES3.SDRWhiteLevel
} RKG_DISP_MPO_PLANE_IN, *PRKG_DISP_MPO_PLANE_IN;

// 合成后参数折算进各平面（算式见上面"合成后参数折算进各平面"一节）。
// 一个平面折算后的副本：Out 是 *P 的拷贝，目标矩形按 RkgDispCalcMpoPostCompMap 换成源模式坐标，其余字段不变。
// 返回 1 = 折算了；返回 0 = 平面的目标矩形不在 S 之内（Out 原样拷贝，不折算），或入参为空。
// S 之外的部分折算后会落到 T 之外，T 之外按规定是黑色，所以这样的平面不放行（内核在呈现路径上同样要求各平面的
// 裁剪矩形落在虚拟模式矩形之内，见 docs/external/dxgkrnl/virtual-mode.md"合成后参数：呈现"）。
uint32_t RkgDispCalcMpoPostCompFoldPlane(const RKG_DISP_MPO_POSTCOMP_IN *In, const RKG_DISP_MPO_PLANE_IN *P,
                                         RKG_DISP_MPO_PLANE_IN *Out);

// 一次核对（第 3 版的一次设扫描地址）的入参。
//   ModeWidth / ModeHeight 是本源的模式（桌面尺寸），判目标矩形用；
//   Post 是本源的合成后参数，为空表示没给；恒等的一项按没给处理。不恒等时先按 RkgDispCalcMpoPostCompJudge
//   判这一项，再要求每个开着的平面的目标矩形在 S 之内，然后把各平面折算（RkgDispCalcMpoPostCompFoldPlane），
//   后面各条判据都按折算后的平面判；层 0 改按"桌面窗口裁剪加缩放"的规则判（见 RkgDispCalcMpoCheck3 的实现）；
//   PostFlip 非 0 表示翻页会按折算后的平面写窗口。为 0 时，各条判据都通过的折算仍整次拒绝（字段码
//   RKG_DISP_MPO_F_POST_COMP）：翻页按平面原值写窗口，放行会让画面与系统以为的位置不同。
//   OutputColorSpace 是本源所在目标的输出色彩空间（RKG_DISP_SET_TIMING_CS_*；0 = G22_P709、12 = G2084_P2020）：
//   RGB 平面的颜色空间必须等于它（硬件没有色调映射，不做混用）；YUV 平面由 RkgDispCalcMpoYuvCsc 按它选矩阵，
//   取不到矩阵时拒；
//   Encoding 是本口线路编码（RKG_DISP_WIRE_*），WireCsc 是线路的 CSC 模式（RkgDispCalcYuvCsc 的结果）；
//   两项只给 YUV 平面的矩阵选择用：线路是 YCbCr 时平面的矩阵必须与线路相同才直通；
//   DeskGeom 是本口桌面窗口的窗口几何记录（含义见 RKG_DISP_MPO_CHECK3_GROUP_IN）；
//   Pool 是本源的池（RkgDispCalcMpoPool 的结果），为空表示开关关着或池没算过，此时按单平面接。
typedef struct _RKG_DISP_MPO_CHECK3_IN {
  uint32_t                       Source;
  uint32_t                       ModeWidth;
  uint32_t                       ModeHeight;
  const RKG_DISP_MPO_POSTCOMP_IN *Post;
  uint32_t                       PostFlip;
  uint32_t                       OutputColorSpace;
  uint32_t                       Encoding;
  uint32_t                       WireCsc;
  uint32_t                       PlaneCount;
  const RKG_DISP_MPO_PLANE_IN    *Planes;
  const RKG_DISP_MPO_POOL        *Pool;
  const RKG_DISP_WIN_GEOM        *DeskGeom;
} RKG_DISP_MPO_CHECK3_IN, *PRKG_DISP_MPO_CHECK3_IN;

// 核对的结果。
#define RKG_DISP_MPO_CHK_OK      0u   // 全部平面都合，Planes 是开着的平面数
#define RKG_DISP_MPO_CHK_OFF     1u   // 没有开着的平面（关平面翻页）：不写任何窗口，继续扫上一帧
#define RKG_DISP_MPO_CHK_REJECT  2u   // 拒绝：Plane、Field、Value 说明第几个平面、哪个字段、取值多少

// 失败字段码。字段名见 RkgDispCalcMpoFieldName，日志按"平面序号 + 字段名 + 取值"写。
#define RKG_DISP_MPO_F_NONE        0u
#define RKG_DISP_MPO_F_PARAM       1u    // 入参、平面表或输出为空
#define RKG_DISP_MPO_F_SOURCE      2u    // VidPnSourceId
#define RKG_DISP_MPO_F_COUNT       3u    // PlaneCount
#define RKG_DISP_MPO_F_POST_COMP   4u    // pPostComposition
#define RKG_DISP_MPO_F_POOL        5u    // 本源的池放不下这么多平面
#define RKG_DISP_MPO_F_LAYER       6u    // LayerIndex
#define RKG_DISP_MPO_F_WINDOW      7u    // 层号对上的窗口
#define RKG_DISP_MPO_F_FORMAT      8u    // 分配格式
#define RKG_DISP_MPO_F_SRC_LEFT    9u
#define RKG_DISP_MPO_F_SRC_TOP     10u
#define RKG_DISP_MPO_F_SRC_RIGHT   11u
#define RKG_DISP_MPO_F_SRC_BOTTOM  12u
#define RKG_DISP_MPO_F_SRC_WIDTH   13u   // 降采样时的奇宽
#define RKG_DISP_MPO_F_DST_RIGHT   14u   // 空宽、整块在左边界外或越过模式宽
#define RKG_DISP_MPO_F_DST_BOTTOM  15u   // 空高、整块在上边界外或越过模式高
#define RKG_DISP_MPO_F_SCALE       16u   // 倍率（按 1/1000 报）
#define RKG_DISP_MPO_F_ROTATION    17u
#define RKG_DISP_MPO_F_FLIP        18u
#define RKG_DISP_MPO_F_BLEND       19u
#define RKG_DISP_MPO_F_COLOR_SPACE 20u
#define RKG_DISP_MPO_F_STRETCH     21u
#define RKG_DISP_MPO_F_SDR_WHITE   22u
#define RKG_DISP_MPO_F_LAYER_TWICE 23u   // 同一个层号出现在两个平面上
#define RKG_DISP_MPO_F_LAYOUT      24u   // 分配布局不是线性或 AFBC
#define RKG_DISP_MPO_F_ALLOC_WIDTH 25u   // AFBC 分配宽为 0，或源矩形越过分配宽
#define RKG_DISP_MPO_F_ALLOC_HEIGHT 26u  // AFBC 分配高为 0，或源矩形越过分配高
#define RKG_DISP_MPO_F_AFBC_TOP_GT4 27u  // 隔 3 行取（GT4）时 AFBC 源的顶边不是 4 的倍数
#define RKG_DISP_MPO_F_AFBC_TOP_GT2 28u  // 隔 1 行取（GT2）时 AFBC 源的顶边不是 2 的倍数
#define RKG_DISP_MPO_F_ALLOC_SEGMENT 29u // YUV 平面的分配不在可扫描段（取值是段集合）
#define RKG_DISP_MPO_F_CHROMA_OFFSET 30u // 半平面 YUV 平面的色度起点为 0（取值是色度起点）
#define RKG_DISP_MPO_F_OUTPUT_CS   31u   // 本源的输出色彩空间收不下 YUV 平面（取值是本源的输出色彩空间）

// 字段码的最大值。新增字段码时改这里：拒绝计数的数组按它留余量，编译期断言也按它比较，
// 只加号码而漏改这里，新增的号码会与去重槽撞上而编不过。
// 字段码 0～31 与 MpoRejectCount 的 32 格一一对应；不按字段码去重的原因（求不到端口、源号越界、别的源的
// 归属行）各用自己的计数，不占这 32 格（见 driver/dispout_mpo.c 的 RKG_DISP_MPO_REJ_SLOTS）。
#define RKG_DISP_MPO_F_LAST        RKG_DISP_MPO_F_OUTPUT_CS

// =====================================================================================================================
// 层 0（桌面窗口）的几何：核对与翻页共用
// =====================================================================================================================
// 虚拟模式下系统让平面 0 自己放大：源矩形可以是分配中的一块、目标矩形可以不铺满源模式（之外由端口背景色填，
// 本口 DSP_BG 在点亮时按线路编码写黑——RGB 0、YCbCr 0x20010200）。层 0 的屏上几何按两步复合：
//   先取平面的源矩形与目标矩形（源模式坐标），再把目标矩形按本口窗口几何记录的映射换到本口有效区
//   （记录把源模式整幅映射到缩放计划的矩形；记录是 1:1 时屏上目标矩形就是平面的目标矩形）。
// 因子按复合后的源与目标矩形算，算式与桌面窗口的缩放同一份（RkgDispCalcScaleFactor，主线 vop2_scale_factor）。
// 源矩形是整幅分配、目标矩形铺满源模式（Whole = 1）时等同现行的整幅扫：核对照旧放行，翻页仍按窗口几何记录写。
typedef struct _RKG_DISP_MPO_LAYER0_GEOM {
  uint32_t ScreenW;        // 本口有效区（窗口几何记录的有效区；没有记录时是本源模式）
  uint32_t ScreenH;
  int32_t  SrcLeft;        // 分配内的源矩形（平面的原值）
  int32_t  SrcTop;
  uint32_t SrcW;
  uint32_t SrcH;
  int32_t  DstLeft;        // 复合后的屏上目标矩形（本口有效区内；平面目标矩形铺满源模式时是缩放计划的矩形）
  int32_t  DstTop;
  int32_t  DstRight;
  int32_t  DstBottom;
  uint32_t FactorX;        // SCL_FACTOR 的横向因子（放大 16 位小数、缩小 12 位小数），1:1 的轴写 0
  uint32_t FactorY;
  uint32_t ModeX;          // RKG_DISP_SCALE_MODE_*，按复合后的矩形判
  uint32_t ModeY;
  uint32_t StretchQuality; // 层 0 平面的拉伸质量（RKG_DISP_MPO_SQ_*）：Esmart 桌面按它选横向放大的滤波
                           // （RkgDispCalcMpoSclFilter）。核对试算取平面原值，翻页一侧取 RkgDispCalcMpoFlipQuality
                           // 换算后的值
  uint32_t Whole;          // 1 = 整幅 1:1：源矩形是整幅分配、目标矩形铺满源模式
} RKG_DISP_MPO_LAYER0_GEOM, *PRKG_DISP_MPO_LAYER0_GEOM;

// 层 0 的复合几何。P 是层 0 的平面（源与目标矩形、分配宽高、行距、拉伸质量；不判对错，判定归核对），
// Rec 是本口的窗口几何记录（可为空：没有记录、正赶上改写或记录的源宽高与本源模式不等时按 1:1 复合），
// ModeW/ModeH 是本源模式（平面目标矩形的坐标空间）。纯函数，任意 IRQL；P 或 Out 为空时 Out 清 0。
// 写表入参的填法见下面的 RkgDispCalcMpoLayer0WinIn（CL_IN 与 CL_AFBC_IN 在下面才定义）。
void RkgDispCalcMpoLayer0Geom(const RKG_DISP_MPO_PLANE_IN *P, const RKG_DISP_WIN_GEOM *Rec,
                              uint32_t ModeW, uint32_t ModeH, RKG_DISP_MPO_LAYER0_GEOM *Out);

// 叠加层的路径几何：先按 ClipRect 裁剪，再把 DstRect 从源模式换到本口目标坐标。P 原样拷到 Out，
// 仅替换源与目标矩形；ScreenW/H 回本口有效区。返回值是 dispout_calc.h 的 RKG_DISP_MPO_PATH_*。
// SCALE 同样填好 Out，调用方继续用原窗口写表拒绝；PARAM 时 Out 保留 P 的原矩形。
uint32_t RkgDispCalcMpoOverlayPath(const RKG_DISP_MPO_PLANE_IN *P, const RKG_DISP_WIN_GEOM *Rec,
                                   uint32_t ModeW, uint32_t ModeH, RKG_DISP_MPO_PLANE_IN *Out,
                                   uint32_t *ScreenW, uint32_t *ScreenH);

typedef struct _RKG_DISP_MPO_CHECK3 {
  uint32_t Result;
  uint32_t Planes;      // 开着的、放行的平面数
  uint32_t Plane;       // 失败平面在平面表里的序号（0 起）；分组核对时是整次调用里的序号
  uint32_t Field;       // RKG_DISP_MPO_F_*
  uint32_t Value;       // 字段取值；矩形按有符号整数存，日志用 %d
  uint32_t LayerIndex;  // 失败平面的层号（入参原值）
  uint32_t Win;         // 失败平面要写的窗口（入参原值）
  uint32_t Source;      // 失败的那一组属于哪个源（分组核对填；单源核对填入参的源）
  uint32_t SrcW;        // 失败平面的源与目标宽高（StretchQuality 拒绝时填，日志用来判是不是真缩放）
  uint32_t SrcH;
  uint32_t DstW;
  uint32_t DstH;
  uint32_t HasAttr;     // 1 = Attr 是失败平面的完整输入，拒绝日志补写矩形、分配宽高与布局
  RKG_DISP_MPO_PLANE_IN Attr;
  const char *Why;      // 字段码表达不了的原因（例如 10 位线性不能扫描），只指向静态串；NULL = 没有
  // 现场拼出的原因串（叠加窗口分派的拒绝，带层号与窗口名）。放在结构里而不是让 Why 指过去：分派结果是
  // 核对函数的局部变量，返回后失效；分组核对又按值拷贝本结构，指向本结构内部的指针拷过去也会指回原处。
  // 空串 = 没有；Why 与它不同时非空，日志先取 Why。
  char WhyText[96];
  uint32_t Folded;      // 1 = 本组带不恒等的合成后参数：Attr 的目标矩形是折算后的，拒绝日志另写合成后参数
} RKG_DISP_MPO_CHECK3, *PRKG_DISP_MPO_CHECK3;

// =====================================================================================================================
// 一次调用里平面按层号归位（核对与第 3 版翻页共用）
// =====================================================================================================================
// 核对放行的组合，翻页不能再拒，所以层号的规则只有这一处：开着的平面层号要小于本口放行的平面数（Limit），
// 同一个层号不能出现在两个平面上；关着的平面层号越过 RKG_DISP_MPO_MAX_PLANES 时不算提到（没有窗口可关）。
// 平面不必按层号排，也不必有层 0。WDK 写明，一次翻页可以只提要换的平面，前一次开着、这一次没提的平面要照旧显示，
// 不翻页；同一个垂直同步里系统可以分两次调用各翻一个平面
// [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/multiplane-overlay-vidpn-presentation]。
#define RKG_DISP_MPO_LS_NONE  0xFFu   // Index[] 里的"这一层这次没提"

typedef struct _RKG_DISP_MPO_LS_PLANE {
  uint32_t LayerIndex;   // DXGK_MULTIPLANE_OVERLAY_PLANE3.LayerIndex
  uint32_t Enabled;      // InputFlags.Enabled（核对请求里的平面都开着）
} RKG_DISP_MPO_LS_PLANE, *PRKG_DISP_MPO_LS_PLANE;

typedef struct _RKG_DISP_MPO_LAYER_SET {
  uint32_t Result;       // RKG_DISP_MPO_CHK_OK、OFF（没有开着的平面）或 REJECT
  uint32_t Plane;        // 拒绝时：平面在调用里的序号
  uint32_t Field;        // 拒绝时：RKG_DISP_MPO_F_PARAM、F_COUNT、F_LAYER 或 F_LAYER_TWICE
  uint32_t Value;        // 拒绝时的取值（平面数或层号）
  uint32_t Listed;       // 这次提到的层（位 n = 层 n，开着与关着都算）
  uint32_t On;           // 这次开着的层
  uint32_t Index[RKG_DISP_MPO_MAX_PLANES];   // 层号 → 平面序号；RKG_DISP_MPO_LS_NONE = 没提
} RKG_DISP_MPO_LAYER_SET, *PRKG_DISP_MPO_LAYER_SET;

// 返回 RKG_DISP_MPO_CHK_*，Out 一定填好。Count 为 0 回 OFF；Count 超过 RKG_DISP_MPO_MAX_PLANES 按 F_COUNT 拒；
// Limit 为 0 按 1 算（桌面那一层永远放行）。
uint32_t RkgDispCalcMpoLayerSet(const RKG_DISP_MPO_LS_PLANE *Planes, uint32_t Count, uint32_t Limit,
                                RKG_DISP_MPO_LAYER_SET *Out);

// =====================================================================================================================
// 叠加窗口的分派（核对与第 3 版翻页共用）
// =====================================================================================================================
// 池里桌面之下的两个叠加窗口自上而下记为"上窗口"（Pool.Overlay）与"下窗口"（Pool.Overlay2；第二个口没有）。
// 线性 YUV 只能进 Esmart，AFBC 只能进 Cluster（AFBC 解码器在 Cluster 里），线性 RGB 两种都行。第一个口的两个叠加
// 窗口一个 Cluster、一个 Esmart（见 layer-pool 的槽位表），而系统只给一个叠加层时多用层 1；按层号固定取窗口会让
// 第一个口收不下 YUV，所以每层分到哪个窗口按这一次调用算。判定次序（第一条不合就停）：
//   1. 这次调用之后开着的叠加层数 n = 列出而开着的层 + 没列出而调用之前开着的层；
//   2. n = 2：层 1 取上窗口、层 2 取下窗口（与按层号固定取相同）；列出的层不合窗口类别时拒；没列出而开着的层不在
//      层号要求的窗口上时拒（只有翻页带它的原窗口，核对的两个状态里不会出现）；
//   3. n = 1：没列出而开着的那层留在原窗口；列出的那层按次序取第一个合需要的窗口（层号对应的缺省窗口 → 另一个
//      叠加窗口），都不合时按第 2 条的原因拒。线性 RGB 因此总回到缺省窗口，与按层号固定取相同；只有线性 YUV 与
//      AFBC 会用到另一个窗口；
//   4. 池里的叠加窗口调用之前开着、这一次没有任何层落在它上面时，这一笔关掉它（按窗口关，不按层关）；同一窗口不会
//      既写又关。下窗口的槽号低于上窗口，单层放到下窗口仍在桌面之下，上下次序不变。
#define RKG_DISP_MPO_AS_LAYERS  2u   // 叠加层：层 1、层 2

// 一层在这次调用里的状态。
#define RKG_DISP_MPO_AS_NONE  0u   // 没有这一层：没列出，调用之前也没开着
#define RKG_DISP_MPO_AS_ON    1u   // 列出而开着
#define RKG_DISP_MPO_AS_OFF   2u   // 列出而关着（WasWin 是它关之前在的窗口）
#define RKG_DISP_MPO_AS_OPEN  3u   // 没列出而调用之前开着（WasWin 是它现在所在的窗口）

// 这一层要的窗口类别。
#define RKG_DISP_MPO_NEED_ANY     0u   // 线性 RGB：哪种窗口都行
#define RKG_DISP_MPO_NEED_ESMART  1u   // 线性 YUV：要 Esmart 窗口（Y2R 与色度平面在它里面）
#define RKG_DISP_MPO_NEED_CLUSTER 2u   // AFBC：要 Cluster 窗口（AFBC 解码器在它里面）

// 窗口编号（RKG_DISP_WIN_*）里 CLUSTER0 的编号就是 0，所以窗口编号不能拿 0 当"没有窗口"：每一格、每一层"有没有
// 窗口"的判断都另给一位（本节 WasOn、ASSIGN 的 CloseOn、FLIP_IN 与 FLIP 的 CloseOn、CLOSE_IN 的 OverOn、RESET_IN 的
// WinOn/DeskOn、RESET 的 ClosedOn、RKG_DISP 的 MpoFlipWinOn）。位是 0 就是没有窗口，窗口编号按原样寄存器里的值，
// CLUSTER0 与别的窗口一路同等对待。
typedef struct _RKG_DISP_MPO_AS_LAYER {
  uint32_t State;    // RKG_DISP_MPO_AS_*
  uint32_t Need;     // RKG_DISP_MPO_NEED_*
  uint32_t WasWin;   // 调用之前所在的窗口（State 为 OFF、OPEN，或换过窗口的 ON）：可以是 CLUSTER0（0）；有没有看 WasOn
  uint32_t WasOn;    // 1 = WasWin 是有效的窗口编号；0 = 调用之前没开着（WasWin 不看）
} RKG_DISP_MPO_AS_LAYER, *PRKG_DISP_MPO_AS_LAYER;

typedef struct _RKG_DISP_MPO_ASSIGN_IN {
  const RKG_DISP_MPO_POOL *Pool;
  RKG_DISP_MPO_AS_LAYER   Layer[RKG_DISP_MPO_AS_LAYERS];   // 层 1、层 2
} RKG_DISP_MPO_ASSIGN_IN, *PRKG_DISP_MPO_ASSIGN_IN;

#define RKG_DISP_MPO_AS_OK     0u   // 分好了
#define RKG_DISP_MPO_AS_PARAM  1u   // 入参为空
#define RKG_DISP_MPO_AS_WINDOW 2u   // 某一层要的窗口类别没有可用的窗口
#define RKG_DISP_MPO_AS_ORDER  3u   // 没列出而开着的层不在层号要求的窗口上

typedef struct _RKG_DISP_MPO_ASSIGN {
  uint32_t           Result;                          // RKG_DISP_MPO_AS_*
  // 每层都给出它这次所在的窗口：列出而开着的层是分到的窗口，开着而没列出的层是它调用之前所在的窗口。哪个下标有窗口
  // 由层状态定（这一层这次开着），不看编号是不是 0：CLUSTER0 的编号就是 0。翻页一律按这里取窗口与池项，不另按层号
  // 固定取。
  uint32_t           Win[RKG_DISP_MPO_AS_LAYERS];
  uint32_t           WinOn;                           // 位 0/1 = Win[0]/Win[1] 是有效的窗口编号（可以是 CLUSTER0）
  RKG_DISP_MPO_WIN   Item[RKG_DISP_MPO_AS_LAYERS];    // Win 那一项窗口的池项（槽、混合器偏移、读通道号与总线号）；
                                                      // 这一层这次不开着时为空项
  uint32_t           Close[RKG_DISP_MPO_AS_LAYERS];   // 这一笔要关的窗口（编号可以是 CLUSTER0）：有没有看 CloseOn
  uint32_t           CloseOn;                         // 位 0/1 = Close[0]/Close[1] 是有效的窗口编号
  uint32_t           Layer;                           // 拒绝时的层号（1、2）
  uint32_t           Field;                           // 拒绝的字段（RKG_DISP_MPO_F_WINDOW）
  uint32_t           Value;                           // 拒绝时的取值（窗口编号）
  char               Why[96];                         // 拒绝原因（英文原文，带层号与窗口名）；收下时为空串
} RKG_DISP_MPO_ASSIGN, *PRKG_DISP_MPO_ASSIGN;

// 按上面四条分派一次。返回 RKG_DISP_MPO_AS_*，Out 一定填好。纯函数，任意 IRQL。
// 核对只交"没有"与"列出而开着"两种状态、WasOn 一律 0；翻页另交"列出而关着"与"没列出而调用之前开着"，WasWin 与
// WasOn 取自现有记录（MpoFlipWin 与 MpoFlipWinOn，以及已生效、待生效两笔里关掉的层）。
uint32_t RkgDispCalcMpoAssign(const RKG_DISP_MPO_ASSIGN_IN *In, RKG_DISP_MPO_ASSIGN *Out);

// 按一张平面表分派：列出而开着的层（层 1、层 2）取这一平面的格式与布局定需要，其余层是"没有"、调用之前所在的窗口 0。
// 只读平面的 LayerIndex、Enabled、Format、Layout 四项，平面表可以是核对请求，也可以是日志与翻页填的一半。
// 返回 RKG_DISP_MPO_AS_*；Pool、Planes 为空或 Out 为空时回 PARAM。
uint32_t RkgDispCalcMpoAssignPlanes(const RKG_DISP_MPO_POOL *Pool, const RKG_DISP_MPO_PLANE_IN *Planes,
                                    uint32_t Count, RKG_DISP_MPO_ASSIGN *Out);

// 一个平面在日志里写的窗口：层 0 是桌面窗口（DeskWin，RKG_DISP_WIN_*），层 1、层 2 是这一次调用的分派结果
// （Asg->Win[层号 - 1]），更大的层号没有窗口。Asg 为空（池没算过、分派失败或开关 0）时叠加层返回 0。放行的平面一定
// 分到了窗口（层 1、层 2 的窗口可以是 CLUSTER0，编号就是 0），所以 0 在通过行里写的仍是 CLUSTER0。
// 核对与翻页写硬件用的是同一份分派结果，日志据它写，才与真正写下去的那个窗口一致。纯函数，任意 IRQL。
uint32_t RkgDispCalcMpoLayerWindow(uint32_t LayerIndex, uint32_t DeskWin, const RKG_DISP_MPO_ASSIGN *Asg);

// 一个平面要的窗口类别：AFBC → Cluster；NV12、YUY2 这类 YUV 格式 → Esmart；其余（线性 RGB 与不认识的格式）→
// 任意：不认识的格式随后按"格式"一条拒，窗口类别不影响结论。核对与翻页都用它填 RkgDispCalcMpoAssign 的 Need，
// 两处不会各判一套。
uint32_t RkgDispCalcMpoPlaneNeed(uint32_t Format, uint32_t Layout);

// 逐平面核对一次第 3 版的请求。返回 RKG_DISP_MPO_CHK_*，Out 一定填好。
// 层号先按 RkgDispCalcMpoLayerSet 判（与翻页同一条规则），再按 RkgDispCalcMpoAssign 给叠加层分池里的窗口（层 0 仍用
// 桌面窗口），之后窗口与格式等逐平面判，失败就停在该平面。
// 关着的平面跳过（关平面不写窗口）。
// 本函数只判一个源（同一个口的一组平面）；一次调用跨源时由 RkgDispCalcMpoCheck3Groups 分组后逐组调用。
uint32_t RkgDispCalcMpoCheck3(const RKG_DISP_MPO_CHECK3_IN *In, RKG_DISP_MPO_CHECK3 *Out);

// =====================================================================================================================
// 按源分组的核对。第 3 版的每个平面自带 VidPnSourceId，一次调用可以跨源
// [SDK: d3dkmddi.h 的 DXGK_MULTIPLANE_OVERLAY_PLANE_WITH_SOURCE2]。分组由调用方做（它才知道端口、池与模式），
// 本节的纯函数只把每组交给 RkgDispCalcMpoCheck3，并把组内序号翻成整次调用的序号。
// =====================================================================================================================
// 一个组：同一个源的那些平面。Global[k] 是组内第 k 个平面在整次调用里的序号，用来报失败平面；
// 为空时直接报组内序号（组内序号与整次调用相同时可以不填）。
typedef struct _RKG_DISP_MPO_CHECK3_GROUP_IN {
  uint32_t                       Source;
  uint32_t                       ModeWidth;    // 本源的桌面宽（判目标矩形）
  uint32_t                       ModeHeight;
  uint32_t                       OutputColorSpace; // 本源所在目标的输出色彩空间（RKG_DISP_SET_TIMING_CS_*）
  uint32_t                       Encoding;     // 本口线路编码（RKG_DISP_WIRE_*）
  uint32_t                       WireCsc;      // 线路的 CSC 模式（RkgDispCalcYuvCsc 的结果）
  uint32_t                       PlaneCount;   // 本组的平面数；不超过 RKG_DISP_MPO_MAX_PLANES
  const RKG_DISP_MPO_PLANE_IN    *Planes;      // 本组的平面，按组内次序
  const uint32_t                 *Global;      // RKG_DISP_MPO_MAX_PLANES 项，组内序号 → 整次调用的序号
  const RKG_DISP_MPO_POOL        *Pool;        // 本源的池；为空表示不看窗口（开关关着或探测档）
  const RKG_DISP_MPO_POSTCOMP_IN *Post;        // 本源不恒等的合成后参数；为空表示没给或恒等
  // 本口桌面窗口的窗口几何记录（RKG_DISP.Desk.DeskGeom[Port]，RkgDispDeskGeomReadOk 读出）：层 0 的目标矩形按它
  // 复合到本口有效区（见 RkgDispCalcMpoLayer0Geom）。为空表示没有记录或正赶上改写——层 0 按 1:1 复合。
  const RKG_DISP_WIN_GEOM        *DeskGeom;
} RKG_DISP_MPO_CHECK3_GROUP_IN, *PRKG_DISP_MPO_CHECK3_GROUP_IN;

// 一次调用的全部组。合成后参数（ppPostComposition）由调用方在分组之前逐项取出：表与项的指针、源号、同一个源
// 给了两项不恒等的取值，在那里拒；恒等的项不交进组；不恒等的项交给同一个源的组（Post），由组内核对折算判定。
// PostFlip 原样交给每一组（含义见 RKG_DISP_MPO_CHECK3_IN）。
typedef struct _RKG_DISP_MPO_CHECK3_GROUPS_IN {
  uint32_t                           GroupCount;
  const RKG_DISP_MPO_CHECK3_GROUP_IN *Groups;
  uint32_t                           PostFlip;
} RKG_DISP_MPO_CHECK3_GROUPS_IN, *PRKG_DISP_MPO_CHECK3_GROUPS_IN;

// 逐组核对。返回 RKG_DISP_MPO_CHK_OK（全部组都放行，Planes 是各组平面数之和）或 RKG_DISP_MPO_CHK_REJECT
// （第一组不合格就停；Out 的 Source 是那一组的源，Plane 是整次调用里的平面序号，其余字段与单源核对相同）。
// 没有组（GroupCount 为 0、Groups 为空或入参为空）按 RKG_DISP_MPO_F_PARAM 拒。
uint32_t RkgDispCalcMpoCheck3Groups(const RKG_DISP_MPO_CHECK3_GROUPS_IN *In, RKG_DISP_MPO_CHECK3 *Out);

// 失败字段码的固定英文名（日志行用）。不认识的值返回 "unknown"。
const char *RkgDispCalcMpoFieldName(uint32_t Field);

// =====================================================================================================================
// 叠加窗口的写表
// =====================================================================================================================
// 一个 Esmart 叠加窗口的 12 笔写（32 位 RGB）：SCL_FACTOR（缩放因子）→ SCL_CTRL（缩放模式）→ CTRL1（YMIRROR 与两个
// 读通道号并成一笔）→ REGION0_CTRL（格式与 RB 交换）→ VIR（行距）→ YRGB_MST（地址）→ ACT_INFO（源尺寸）→ DSP_INFO
// （目标尺寸）→ DSP_ST（位置）→ REGION0_CTRL（WIN_EN）→ CTRL0（R2Y 与 CSC）→ AXI_CTRL（总线号）。
// 同一个窗口扫 YUV 平面时是 14 笔：SCL_FACTOR_YRGB → SCL_FACTOR_CBCR → SCL_CTRL → CTRL1 → REGION0_CTRL（格式码、UV
// 交换、色度隔行位与 RB 交换）→ VIR（亮度行距与色度行距各 16 位）→ YRGB_MST → MST_CBCR → ACT_INFO → DSP_INFO →
// DSP_ST → REGION0_CTRL（WIN_EN）→ CTRL0（Y2R 与 CSC）→ AXI_CTRL；哪一张由格式决定，格式不是 YUV 时走 12 笔那张。
// 字段位置按主线的 Esmart 字段表：RB 交换是 REGION0_CTRL bit14、UV 交换是 bit16、色度隔行位是 bit10 与 bit11，
// R2Y 与 CSC 是 CTRL0 的 bit1 与 [3:2]，总线号是 AXI_CTRL bit1
// [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:349-372]。主线每次平面更新都写总线号与两个读通道号
// [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1352-1356]，本表同样每帧写全，不依赖启用时写过的值。
// 全是影子寄存器，由调用方与桌面窗口同一笔 CFG_DONE 提交，组内顺序不影响结果。
// 本表不写层序与归属（`OVL_LAYER_SEL`、`OVL_PORT_SEL`），也不写窗口延迟：前者归图层池的判据与桌面绑定，后者归
// 图层池的一次性启用。
// 两张表的两笔掩码都按"同一个窗口会在相邻两帧承载 RGB 与 YUV 平面"取：REGION0_CTRL 的格式一笔把格式码、UV 交换、
// 两个色度隔行位与 RB 交换都放进掩码（RGB 时后三位写 0），SCL_CTRL 一笔的掩码是整字的低 16 位（RGB 时色度一组写 0）。
// 12 是 RGB 表的笔数，14 是 YUV 表的笔数，也是写表数组的容量。
#define RKG_DISP_MPO_WIN_WRITES      12u
#define RKG_DISP_MPO_WIN_YUV_WRITES  14u
#define RKG_DISP_MPO_WIN_MAX_WRITES  RKG_DISP_MPO_WIN_YUV_WRITES

// 结果。拒绝时 Out 的笔数是 0，一个寄存器都不写。
#define RKG_DISP_MPO_WIN_OK         0u   // 表已填好
#define RKG_DISP_MPO_WIN_REJ_PARAM  1u   // 入参或输出为空
#define RKG_DISP_MPO_WIN_REJ_WINDOW 2u   // 窗口不是 Esmart0～3（本表只写 Esmart 窗口）
#define RKG_DISP_MPO_WIN_REJ_FORMAT 3u   // 格式不是 32 位 RGB 三种
#define RKG_DISP_MPO_WIN_REJ_RECT   4u   // 源矩形左上为负、宽高不为正，或屏宽高为 0
#define RKG_DISP_MPO_WIN_REJ_OUT    5u   // 目标矩形整块在屏幕外（裁剪后一个像素都不剩）
#define RKG_DISP_MPO_WIN_REJ_MIN    6u   // 裁剪后源或目标小于 4×4
#define RKG_DISP_MPO_WIN_REJ_PITCH  7u   // 行距为 0、不是 4 的倍数，或装不下一行
#define RKG_DISP_MPO_WIN_REJ_PA     8u   // 扫描地址为 0、没页对齐，或整块越过 4 GiB
#define RKG_DISP_MPO_WIN_REJ_IDS    9u   // 读通道号为 0 或大于 0xE，或 YRGB 与 UV 同号
#define RKG_DISP_MPO_WIN_REJ_SCALE  10u  // 倍率超出 1/8～8
#define RKG_DISP_MPO_WIN_REJ_ODD    11u  // 降采样时源宽是奇数（Esmart 的硬件要求）
#define RKG_DISP_MPO_WIN_REJ_ALLOC  12u  // 源矩形越出分配（右边越过分配宽或下边越过分配高），或分配宽高为 0

// 混合器的四个寄存器（src_color、dst_color、src_alpha、dst_alpha）。取值照 Linux vop2_parse_alpha 算
// （RkgDispCalcMpoAlpha），平面的两种混合各一组：预乘 Alpha 是下面四个值（与光标绑定写的相同），不透明是
// 0x00FF01A0、0x00FF0060、0x20、0x74 [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:1804-1861]。
#define RKG_DISP_MPO_MIX_COUNT   4u
#define RKG_DISP_MPO_MIX_V0      0x00FF0124u
#define RKG_DISP_MPO_MIX_V1      0x00FF0060u
#define RKG_DISP_MPO_MIX_V2      0x00000024u
#define RKG_DISP_MPO_MIX_V3      0x00000074u
// Cluster 窗口自己的混合级：CLUSTER0 在 0x610，往后每个 Cluster 0x10 一组（RK3568_CLUSTER0_MIX_SRC_COLOR_CTRL）
// [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.h:516]。
#define RKG_DISP_MPO_CLMIX_BASE  0x610u

// vop2_alpha_config 的六项（全局 Alpha 是 16 位，0xFFFF 是不透明）。
typedef struct _RKG_DISP_MPO_ALPHA_CFG {
  uint32_t SrcPremul;
  uint32_t DstPremul;
  uint32_t SrcPixelAlpha;
  uint32_t DstPixelAlpha;
  uint32_t SrcGlobal;
  uint32_t DstGlobal;
} RKG_DISP_MPO_ALPHA_CFG, *PRKG_DISP_MPO_ALPHA_CFG;

// 照 vop2_parse_alpha 把一组配置换成四个寄存器值（Out[4]）。回 4；入参为空返回 0。
uint32_t RkgDispCalcMpoAlpha(const RKG_DISP_MPO_ALPHA_CFG *Cfg, uint32_t *Out);
// 桌面窗口的第三种混合：层 0 列在平面表里而关着时桌面窗口不遮挡下层（源全局 Alpha 0：0x000001A0、0x00FF0060、0x20、0x74）。
// 叠加平面的混合值只收 0 与 1，这个值只给桌面窗口。
#define RKG_DISP_MPO_DESK_HIDDEN  2u
// 混合值（0 不透明、1 预乘 Alpha、2 桌面隐藏）对应的四个值（Out[4]）。回 4；混合值越界或出参为空返回 0。
uint32_t RkgDispCalcMpoBlendAlpha(uint32_t Blend, uint32_t *Out);
// 桌面窗口（层 0）这一帧的混合。Layer0 是层 0 的状态：0 = 开着且 Blend = 0，1 = 开着且 Blend = 1（预乘 Alpha），
// RKG_DISP_MPO_DESK_HIDDEN = 列在表里而关着。这一帧之后本口没有开着的叠加层时返回 0（不透明：桌面之下只有背景，桌面的
// Alpha 会让背景透出来）；有开着的叠加层时回 Layer0（0、1 或 HIDDEN）
// [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/multiplane-overlay-hardware-requirements.md:16-17]。
uint32_t RkgDispCalcMpoDeskBlend(uint32_t Layer0, uint32_t OverlaysOpen);

// 层 0 在这一次平面表里的状态（列出叠加层的翻页与只提层 0 的翻页共用）。Listed 的位 0 = 表里有层 0，
// On 的位 0 = 层 0 开着，Blend 是层 0 平面属性的混合值（开着时才读），Prev 是本口上一次记下的状态。
// 列着而关着返回 RKG_DISP_MPO_DESK_HIDDEN；列着而开着返回 RKG_DISP_MPO_BLEND_ALPHA（Blend = 1）或 0；
// 没列回 Prev。Next 非空时写进结论，回值同结论。
uint32_t RkgDispCalcMpoLayer0Plan(uint32_t Listed, uint32_t On, uint32_t Blend, uint32_t Prev, uint32_t *Next);
// Cluster 窗口自己的混合级四笔（照 vop2_setup_cluster_alpha，平面 Alpha 不透明）。回 4；不是 CLUSTER0～3 或容量不够返回 0。
uint32_t RkgDispCalcMpoClusterMixWrites(uint32_t Win, RKG_DISP_WIN_WRITE *Out, uint32_t Max);

// 平面分配的布局，与 dispout_calc.h 的 RKG_DISP_LAYOUT_* 同值（本头不包含 dispout.h，照下面格式常量的做法写一份；
// dispout_mpo.c 同时包含两个头，用编译期断言钉住相等）。线性与 AFBC 的窗口写表不同：Cluster 窗口按布局从线性 13 笔
// 与 AFBC 20 笔里选一张，Esmart 窗口只有线性一张。
#define RKG_DISP_MPO_LAYOUT_LINEAR  0u
#define RKG_DISP_MPO_LAYOUT_AFBC    1u

// 线路编码 RGB，与 dispout.h 的 RKG_DISP_WIRE_RGB 同值（dispout_mpo.c 用编译期断言钉住）。写表只区分 RGB 与非 RGB。
#define RKG_DISP_MPO_WIRE_RGB       0u

// =====================================================================================================================
// YUV 平面的格式表、矩阵选择与整块长度
// =====================================================================================================================
// 分配格式的数值。NV12、P010 与 surfdesc.h 的 RKG_D3DFMT_* 同值，YUY2 就是 SDK 枚举里的 D3DDDIFMT_YUY2
// （MAKEFOURCC('Y','U','Y','2')，[SDK: shared/d3dukmdt.h 的 D3DDDIFMT_YUY2]）；dispout_mpo.c 用编译期断言钉住这三个。
// 格式码写在 REGION0_CTRL 的 [5:1]：0x04 YUV420 半平面、0x05 YUV422 半平面、0x06 YUV444 半平面、0x0A 打包 4:2:2，
// 主线把 NV12、NV16、NV24、YUYV 分别写成这四个码并置 UV 交换
// [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:172-219、:286-302]
// [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:15112-15147]。
#define RKG_DISP_MPO_FMT_NV12             0x3231564Eu
#define RKG_DISP_MPO_FMT_P010             0x30313050u
#define RKG_DISP_MPO_FMT_YUY2             0x32595559u

// 一张 YUV 格式的写表描述。Windows 只给 NV12（DXGI 103）与 YUY2（DXGI 107）两种分配格式；NV16、NV24 的硬件能扫，
// 但 Windows 没有对应的分配格式，核对收不到，写表按描述工作（单测用手写的描述核）。
//   Planes 1 = 打包（Y、U、Y、V 一路交错，没有色度平面），2 = 半平面（亮度平面加交错的 CbCr 平面）；
//   LumaBytes 是亮度每像素字节（NV12、NV16、NV24 为 1，YUY2 为 2），行距核对按它判。
typedef struct _RKG_DISP_MPO_YUV_FMT {
  uint32_t    Format;      // 分配格式原值
  uint32_t    Code;        // REGION0_CTRL 的格式码
  uint32_t    HSub;        // 水平色度抽样倍数（1 或 2）
  uint32_t    VSub;        // 垂直色度抽样倍数（1 或 2）
  uint32_t    Planes;      // 平面数：1 打包、2 半平面
  uint32_t    LumaBytes;   // 亮度每像素字节
  uint32_t    UvSwap;      // 1 = 置 REGION0_CTRL 的 UV 交换位
  const char *Name;        // "NV12"、"YUY2"
  const char *Why;         // 不收的原因（为空表示不是 YUV 格式，调用方按"格式"一条拒）
} RKG_DISP_MPO_YUV_FMT, *PRKG_DISP_MPO_YUV_FMT;

// 分配格式 → YUV 写表描述。返回 1 = 收下并填好描述；返回 0 = 不是本表接的格式，Why 是原因串（P010 给出原因，其余为空）。
// 收下的两行：NV12（0x04、2、2、2 平面、1 字节、交换）与 YUY2（0x0A、2、1、1 平面、2 字节、交换）。
uint32_t RkgDispCalcMpoYuvFormat(uint32_t Format, RKG_DISP_MPO_YUV_FMT *Out);

// 矩阵选择的结论。
#define RKG_DISP_MPO_YUV_OK     0u   // 收下：Y2r 与 Csc 可用
#define RKG_DISP_MPO_YUV_REJ    1u   // 拒绝：Why 是原因串

// 矩阵选择的输入。ColorSpace 是平面属性里的 D3DDDI_COLOR_SPACE_TYPE，OutputColorSpace 是本源的输出色彩空间
// （RKG_DISP_SET_TIMING_CS_*），Encoding 是本口线路编码（RKG_DISP_WIRE_*），WireCsc 是线路的 CSC 模式
// （RkgDispCalcYuvCsc 的结果，Encoding 为 RGB 时不用）。
typedef struct _RKG_DISP_MPO_YUV_CSC_IN {
  uint32_t ColorSpace;
  uint32_t OutputColorSpace;
  uint32_t Encoding;
  uint32_t WireCsc;
} RKG_DISP_MPO_YUV_CSC_IN, *PRKG_DISP_MPO_YUV_CSC_IN;

// 矩阵选择的结论。Y2r = 1 时 CTRL0 写 Y2R 位与 CSC 字段（Csc 取 RKG_DISP_CSC_*）；Y2r = 0 时 CTRL0 写 0，即窗口
// 直通（线路与平面的矩阵相同，照主线）。Why 在收下时为空。
// WhyCode 说明拒绝时该写哪个取值：平面的颜色空间不合时字段是 ColorSpaceType、取值是平面的值；本源的输出色彩空间
// 收不下 YUV 平面时字段是本源的输出色彩空间、取值是本源的取值。日志的原因串仍是 Why。
#define RKG_DISP_MPO_YUV_WHY_NONE    0u   // 收下
#define RKG_DISP_MPO_YUV_WHY_PLANE   1u   // 平面的颜色空间（第 1、2 步与第 3 步里按平面判的各条）
#define RKG_DISP_MPO_YUV_WHY_OUTPUT  2u   // 本源的输出色彩空间（既不是 SDR 也不是 HDR10）

typedef struct _RKG_DISP_MPO_YUV_CSC {
  uint32_t    Result;   // RKG_DISP_MPO_YUV_OK / RKG_DISP_MPO_YUV_REJ
  uint32_t    Y2r;
  uint32_t    Csc;
  uint32_t    WhyCode;  // RKG_DISP_MPO_YUV_WHY_*
  const char *Why;
} RKG_DISP_MPO_YUV_CSC, *PRKG_DISP_MPO_YUV_CSC;

// 平面颜色空间 → 窗口的转换矩阵。Esmart 只有 BT601L、BT709L、BT601F、BT2020 四个矩阵，BT.2020 只有限幅
// [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:1226-1243]；一个窗口只有一个 CSC 模式字段，不能在两种 YUV 矩阵
// 之间换算。判定的次序（第一条不合就停）：
//   1. 不是 YCbCr 的颜色空间（0～4、12、14、17、20、21、大于 24、CUSTOM）：拒，yuv plane needs a ycbcr color space；
//   2. HLG（18、19）拒；G24（22～24）拒，它与输出的传递函数不同；
//   3. 输出 SDR（0）：收 5、6、7、8；9 拒（全幅 BT.709 没有矩阵）；10、11、15 拒（BT.2020 原色要换色域）；
//      13、16 拒（ST 2084 的平面要 HDR 输出）。输出 HDR10（12）：收 13、16，其余拒（SDR 平面要色调映射）；
//      其它输出值一律拒（原因串不带数字，取值由调用方写进日志）；
//   4. 矩阵：5、7 → BT601F；6 → BT601L；8 → BT709L；13、16 → BT2020；
//   5. 线路 RGB 时 Y2R = 1、CSC = 上一步的矩阵；线路是 YCbCr 时矩阵等于线路的 CSC 才直通（Y2R = 0、CSC 写 0），
//      不等时拒（一个窗口不能换矩阵）。
uint32_t RkgDispCalcMpoYuvCsc(const RKG_DISP_MPO_YUV_CSC_IN *In, RKG_DISP_MPO_YUV_CSC *Out);

// 一个平面在分配里占的整块字节数（64 位）：线性 RGB 与打包的 YUV = 行距 × 高；半平面的 YUV = 色度起点 + 色度行距 ×
// ceil(高 ÷ vsub)，色度行距 = 行距 × 2 ÷ hsub；AFBC = RkgDispCalcAfbcTotal 的同一算式。AFBC 的行距是超块列数 × 64
// （RkgDispCalcAfbcPitch），本函数由它取回超块列数。返回 1 = 填好；返回 0 = 不认识的格式或参数不合格（Len 写 0）。
uint32_t RkgDispCalcMpoPlaneSpan(uint32_t Format, uint32_t Layout, uint32_t Pitch, uint32_t Height, uint64_t ChromaOffset,
                                 uint64_t *Len);

// 一个平面要写到窗口的全部输入：窗口、格式、布局、缓冲宽高、翻转、读通道号与总线号、行距、本口有效区、源与目标
// 矩形、分配首地址、线路编码。目标矩形与源矩形来自核对放行的那个平面（DXGK_MULTIPLANE_OVERLAY_ATTRIBUTES3 的
// SrcRect / DstRect）；布局、缓冲宽高与行距来自它的分配记录（RKG_DISP_FLIP_ALLOC 的 Layout、Width、Height、Pitch）。
// 扫描地址由写表按源矩形与裁剪结果从分配首地址算出（主线 `vop2_plane_atomic_update` 的同一算式
// [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1293-1307]）。
typedef struct _RKG_DISP_MPO_WIN_IN {
  uint32_t Window;        // 这一平面要写的窗口（RKG_DISP_WIN_*）；Esmart 表只接 ESMART0～3
  uint32_t Format;        // 分配格式，D3DDDIFMT_*（21、22、32 三种 RGB，NV12 与 YUY2 两种 YUV 放行）
  uint32_t FlipVertical;  // 1 = 写 CTRL1 的 YMIRROR（DXGK_MULTIPLANE_OVERLAY_FLAGS.VerticalFlip）
  uint32_t YrgbId;        // 读通道号 YRGB（0x1～0xE），来自池
  uint32_t UvId;          // 读通道号 UV（0x1～0xE），来自池
  uint32_t Bus;           // AXI 总线号（0 或 1），来自池；Esmart 表写进 AXI_CTRL bit1
  uint32_t Encoding;      // 本口的线路编码（RKG_DISP_WIRE_*，0 = RGB）：非 RGB 时窗口置 R2Y 与 CSC
  uint32_t Csc;           // R2Y 用的 CSC 模式（RKG_DISP_CSC_*）；Encoding 为 RGB 时不用
  uint32_t Pitch;         // 行距（字节）
  uint32_t StretchQuality; // 平面的拉伸质量（DXGK_MULTIPLANE_OVERLAY_ATTRIBUTES3.StretchQuality，
                          // RKG_DISP_MPO_SQ_*；翻页一侧是 RkgDispCalcMpoFlipQuality 换算后的值）：Esmart 表按它选
                          // 横向放大的滤波（RkgDispCalcMpoSclFilter）
  uint32_t ScreenW;       // 本口有效区宽，目标矩形按它裁剪
  uint32_t ScreenH;       // 本口有效区高
  int32_t  SrcLeft;       // 源矩形（分配内的像素坐标，非负）
  int32_t  SrcTop;
  int32_t  SrcRight;
  int32_t  SrcBottom;
  int32_t  DstLeft;       // 目标矩形（源模式内的像素坐标，左、上可为负）
  int32_t  DstTop;
  int32_t  DstRight;
  int32_t  DstBottom;
  uint64_t Pa;            // 分配首地址（分配左上角像素的物理地址）；源矩形的起点由写表加上
  uint32_t Layout;        // 分配布局（RKG_DISP_MPO_LAYOUT_*）：Cluster 窗口按它选写表
  uint32_t BufW;          // 分配宽（像素）：源矩形必须在分配之内；AFBC 表的头表行距与 [15:0] 按它算，超块列数按源宽
  uint32_t BufH;          // 分配高
  // ---- 以下三项只有 YUV 平面用；32 位 RGB 平面填 0 ----
  uint64_t ChromaOffset;  // 半平面格式的色度平面在分配内的起点（字节，RKG_DISP_FLIP_ALLOC.ChromaOffset）
  uint32_t Y2r;           // 1 = CTRL0 写 Y2R 与 CSC（RkgDispCalcMpoYuvCsc 的结论）
  uint32_t YuvCsc;        // Y2r 为 1 时写进 CTRL0 [3:2] 的矩阵（RKG_DISP_CSC_*）
} RKG_DISP_MPO_WIN_IN, *PRKG_DISP_MPO_WIN_IN;

// 写表的结果。
typedef struct _RKG_DISP_MPO_WIN_PLAN {
  uint32_t           Result;                              // RKG_DISP_MPO_WIN_*
  uint32_t           Writes;                              // 笔数（RGB 12 笔，YUV 14 笔）
  RKG_DISP_WIN_WRITE W[RKG_DISP_MPO_WIN_MAX_WRITES];      // 写表，按写入顺序
  uint32_t SrcX;        // 裁剪后要扫的源区域在分配内的左上角（像素）
  uint32_t SrcY;
  uint32_t SrcW;        // 裁剪后的源宽高
  uint32_t SrcH;
  uint32_t DstX;        // 裁剪后的目标位置（非负）
  uint32_t DstY;
  uint32_t DstW;        // 裁剪后的目标宽高
  uint32_t DstH;
  uint32_t Mst;         // 扫描地址 = Pa + 首行 × 行距 + SrcX × 每像素字节；首行不翻转时是 SrcY，垂直翻转时是要扫的
                        // 最后一行（SrcY + SrcH − 1），硬件从这一行起逐行向上取。YUV 平面的色度地址在 W 里
  uint32_t ActInfo;     // ACT_INFO 的整字
  uint32_t DspInfo;     // DSP_INFO 的整字
  uint32_t DspSt;       // DSP_ST 的整字
  uint32_t SclFactor;   // SCL_FACTOR_YRGB 的整字
  uint32_t SclCtrl;     // SCL_CTRL 的整字
  uint32_t FormatCode;  // 写进 REGION0_CTRL 的 VOP2 格式码
  uint32_t RbSwap;      // 1 = REGION0_CTRL 的 RB 交换位要置
} RKG_DISP_MPO_WIN_PLAN, *PRKG_DISP_MPO_WIN_PLAN;

// 一个 Esmart 叠加窗口的写表。返回 RKG_DISP_MPO_WIN_*，Out 一定填好（拒绝时全 0）。
// 目标矩形的左、上为负或右、下越过本口有效区时先裁：目标裁到屏内，源按同一比例前移并缩短，扫描地址跟着后移
// （照光标的裁剪 RkgDispCalcCursorAxis（dispout_calc.c），只多一条按倍率换算）[EXT-VOP]。
// 格式是 NV12、YUY2 时写 YUV 的 14 笔：裁剪之后源起点按色度抽样取整（hsub = 2 时 x 为奇数加 1、源宽减 1；vsub = 2 时
// y 同理），行距按亮度每像素字节判，色度地址 = 首地址 + 色度起点 + 色度首行 × 色度行距 + (x ÷ hsub) × 2，4 GiB 的上限
// 按色度平面的最后一个字节判 [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:7042-7130、:7865-7890]。
uint32_t RkgDispCalcMpoWindowWrites(const RKG_DISP_MPO_WIN_IN *In, RKG_DISP_MPO_WIN_PLAN *Out);

// YUV 平面的 14 笔写表，按传入的格式描述工作（不按格式码查表）：NV16、NV24 的硬件能扫，Windows 没有对应的分配格式，
// 只有单测用手写的描述走到这条路径。格式是 NV12 与 YUY2 时 RkgDispCalcMpoWindowWrites 调本函数，两张表不会各写一套。
// 返回 RKG_DISP_MPO_WIN_*，Out 一定填好（拒绝时全 0）。
uint32_t RkgDispCalcMpoYuvWrites(const RKG_DISP_MPO_WIN_IN *In, const RKG_DISP_MPO_YUV_FMT *Fmt,
                                 RKG_DISP_MPO_WIN_PLAN *Out);

// 一个轴的滤波码（写进 SCL_CTRL 的 4 位字段的高 2 位）：0 最近邻、1 双线性、2 双三次（放大）或平均（缩小）[TRM]。
// 判定次序（第一条命中就停）：
//   1. 这一轴不是放大（不缩放或缩小）：1。缩小一律双线性——两份参考实现的两个缩小都用双线性 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:577-584]、[参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:6047-6050]，
//      1:1 时与现在的 SCL_CTRL 值相同；
//   2. 这一轴是竖向：1。两份参考实现在 RK3588 上的竖向放大都用双线性，TRM 没有写竖向双三次的行缓冲与宽度约束；
//   3. 拉伸质量是 2（HIGH，"硬件支持的最高档" [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ne-d3dkmddi-_dxgk_multiplane_overlay_stretch_quality.md:55-61]）：2，即横向放大的双三次；
//   4. 其余（拉伸质量 0 或 1）：1。核对时 0 在缩放下被拒；翻页一侧的 0 先经 RkgDispCalcMpoFlipQuality 换成 2，
//      到这里不会再有 0。保留这一步只为本函数对任意输入都有定义。
// Mode 取 RKG_DISP_SCALE_MODE_*（与写表判缩放模式同一个来源）。本函数只判滤波，不判倍率。
uint32_t RkgDispCalcMpoSclFilter(uint32_t Mode, uint32_t Horizontal, uint32_t StretchQuality);

// 翻页（第 3 版设扫描地址）给的拉伸质量换成写表用的值：1（BILINEAR）、2（HIGH）照用；其余取值（含 0）按 2。
// 理由：
//   - 枚举只定义 1 与 2，0 没有定义 [SDK: d3dkmddi.h 的 DXGK_MULTIPLANE_OVERLAY_STRETCH_QUALITY]；
//   - 开发板实测：系统核对（CheckMultiPlaneOverlaySupport3）对同一平面一律给 2，翻页
//     （SetVidPnSourceAddressWithMultiPlaneOverlay3）给的属性里拉伸质量一律是 0（叠加层与层 0 都是），按原值写表
//     时横向放大成了双线性，与核对放行时试算的滤波不同；
//   - 参考实现在 RK3588 上所有窗口的横向放大一律双三次 [参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:6035
//     起（rk3588_vop_win_data 的 hsu_filter_mode）]。
// 只用于翻页一侧（叠加层的 RkgDispMpoFlipPrepare 与层 0 的桌面窗口）；核对一侧照原值判（缩放时 0 照旧拒）。
// 翻页一侧不按拉伸质量拒绝，3 起的取值同样按 2 写表。返回 RKG_DISP_MPO_SQ_BILINEAR 或 RKG_DISP_MPO_SQ_HIGH。
uint32_t RkgDispCalcMpoFlipQuality(uint32_t SysQuality);

// 由一个平面（核对与翻页同一份 RKG_DISP_MPO_PLANE_IN）、它分到的池项（层 0 是桌面项，叠加层是 RkgDispCalcMpoAssign
// 分到的那一项）、本口有效区、分配首地址与线路编码拼出写表入参。要写的窗口取 PoolWin->Win，与读通道号、总线号同一
// 来源。核对与翻页都经它拼，两处不会各拼一套。P 或 PoolWin 为空时 Out 全 0。
// 拉伸质量也从 P 搬入（StretchQuality）：核对与翻页对同一个平面给出同一个写表入参，单测按同一入参比对两处的值。
// YUV 平面的三项（ChromaOffset、Y2r、YuvCsc）由调用方在调用之后补：矩阵选择要本源的输出色彩空间与线路的 CSC，
// 本函数不收这两项。
void RkgDispCalcMpoPlaneWinIn(const RKG_DISP_MPO_PLANE_IN *P, const RKG_DISP_MPO_WIN *PoolWin, uint32_t ScreenW,
                              uint32_t ScreenH, uint64_t Pa, uint32_t Encoding, uint32_t Csc, RKG_DISP_MPO_WIN_IN *Out);

// 核对试算写表用的占位地址：核对时还不知道平面的地址，取一个页对齐、远低于 4 GiB 的值，让写表只按几何判。
// 地址本身（段地址能否换成 PA、整块是否在段内）由翻页核。
#define RKG_DISP_MPO_CHECK_PA     0x00100000ull

// 关一个 Esmart 窗口：两笔读改写。第 1 笔 REGION0_CTRL 清 WIN_EN 与 UV 交换（同一窗口在相邻两帧可能承载 RGB 与
// YUV 平面，UV 交换留着会让下一个平面按 YUV 解读），第 2 笔 CTRL0 清 Y2R；格式位与色度隔行位保持现值，CSC 字段
// 也保持现值（R2Y 一起清 0 后它不起作用）[DSP-SCAN-CURS]。
// 回笔数（成功 2）；窗口不是 Esmart、Out 为空或 Max 小于 2 返回 0（写不完两笔就一笔都不写）。
uint32_t RkgDispCalcMpoWinCloseWrites(uint32_t Window, RKG_DISP_WIN_WRITE *Out, uint32_t Max);

// 一个混合器的四笔写（MixerOff 是混合器第一个 Alpha 寄存器的偏移，来自池的 MixerOff）。
// Blender 取 RKG_DISP_MPO_BLEND_ALPHA（预乘 Alpha）或 0（不透明）。MixerOff 为 0（窗口在本口首槽，不经混合器）时
// 返回 0 笔且不算失败：没有要写的混合器（首槽的窗口不经混合器，见 RkgDispCalcMixer 的 RKG_DISP_MIXER_REJ_BOTTOM）。
// 回笔数（4）；参数不合格返回 0。
uint32_t RkgDispCalcMpoMixerWrites(uint32_t MixerOff, uint32_t Blend, RKG_DISP_WIN_WRITE *Out, uint32_t Max);

// 上面结果码的固定英文名（日志行用）。不认识的值返回 "unknown"。
const char *RkgDispCalcMpoWinName(uint32_t Result);

// 窗口编号（RKG_DISP_WIN_*）的英文名（日志行用），例如 "CLUSTER0"、"ESMART0"。不是池用的窗口时回 "none"：窗口编号
// 0 是 CLUSTER0 的合法编号，不是"没有窗口"，所以这个函数不再把 0 写成 "none"。窗口名只能用这个函数取：
// RkgDispCalcMpoWinName 收的是结果码，传入窗口编号会打出一句不相干的原因。
const char *RkgDispCalcMpoWinLabel(uint32_t Window);

// =====================================================================================================================
// 启用的三条核对与一次性写；光标绑定的三笔读改写
// =====================================================================================================================
// 为什么放纯头：能不能启用只看四个寄存器现值与池里的四个值，要写的整字也是从现值算的。都不访问硬件，放这里就能
// 用开发板上的读数逐位核对（test/disp/mpo_win.c 的 M6 enable）。驱动只读寄存器、写原因与写寄存器。
//
// 寄存器位定义：两个读通道号在窗口 CTRL1 的 [8:4] 与 [16:12]，总线号在 AXI_CTRL 的 bit1，
// SMART_DLY_NUM 每个 ESMART 一字节、值 23 [EXT-VOP]。
// 图层池的启用只写窗口延迟这一项：读通道号与总线号每帧随叠加窗口的写表写（主线每次平面更新都写这三项
// [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1352-1356]），启用时不写、撤回时也不写回。
#define RKG_DISP_MPO_READ_ID_MASK     RKG_DISP_WIN_CTRL1_ID_MASK   // 0x0001F1F0，同 dispout_regs.h
#define RKG_DISP_MPO_READ_YRGB_SHIFT  4u
#define RKG_DISP_MPO_READ_UV_SHIFT    12u
#define RKG_DISP_MPO_AXI_BUS_MASK     0x00000002u
#define RKG_DISP_MPO_SMART_DLY        23u
#define RKG_DISP_MPO_SMART_DLY_OFF    0x6F8u        // SMART_DLY_NUM，每个 ESMART 一字节

// 三笔的输入：窗口编号（定窗口延迟落在 SMART_DLY_NUM 的哪一字节）、三个寄存器的整字现值、池里的四个值。
typedef struct _RKG_DISP_MPO_ENABLE_IN {
  uint32_t Win;
  uint32_t Ctrl1;
  uint32_t Axi;
  uint32_t Dly;
  uint32_t YrgbId;
  uint32_t UvId;
  uint32_t Bus;
} RKG_DISP_MPO_ENABLE_IN, *PRKG_DISP_MPO_ENABLE_IN;

// 三笔的结果。AxiWrite / DlyWrite 为 0 表示那一笔算出来的值与现值相同，不用写；CTRL1 总是写。
// Byte 是本窗口在 SMART_DLY_NUM 里的字节序号（0～3），日志按它写 "delay 23 in byte N"。
typedef struct _RKG_DISP_MPO_ENABLE_OUT {
  uint32_t New1;
  uint32_t NewAxi;
  uint32_t NewDly;
  uint32_t AxiWrite;
  uint32_t DlyWrite;
  uint32_t Byte;
} RKG_DISP_MPO_ENABLE_OUT, *PRKG_DISP_MPO_ENABLE_OUT;

// 第二个口光标绑定 ESMART1 时的三笔读改写（读通道号、总线号、窗口延迟）。返回 RKG_DISP_MPO_R_OK；入参或输出为空、
// 窗口不是 Esmart0～3 时返回 RKG_DISP_MPO_R_PARAM，此时 Out 全 0、一笔不写。
uint32_t RkgDispCalcMpoEnableIds(const RKG_DISP_MPO_ENABLE_IN *In, RKG_DISP_MPO_ENABLE_OUT *Out);

// 图层池启用一个叠加窗口时的一次性写：Esmart 是 SMART_DLY_NUM 里本窗口的一字节（值 23，Linux 给四个 ESMART 都写它），
// 现值已经是 23 时 0 笔；Cluster 没有要写的（窗口延迟不写，原因见下面 Cluster 一节），0 笔。
typedef struct _RKG_DISP_MPO_POOL_INIT {
  uint32_t           Writes;   // 0 或 1
  RKG_DISP_WIN_WRITE W[1];     // 整字写（掩码全 1），值已按现值合好
  uint32_t           Byte;     // Esmart：本窗口在 SMART_DLY_NUM 里的字节序号（0～3），日志用
} RKG_DISP_MPO_POOL_INIT, *PRKG_DISP_MPO_POOL_INIT;

// Dly 是 SMART_DLY_NUM 的整字现值（Cluster 不用）。返回 RKG_DISP_MPO_R_OK；输出为空或窗口不是 Esmart0～3、
// Cluster0～3 时返回 RKG_DISP_MPO_R_PARAM，Out 全 0。Cluster 窗口回 OK 且 0 笔（没有一次性写）。
uint32_t RkgDispCalcMpoPoolInit(uint32_t Win, uint32_t Dly, RKG_DISP_MPO_POOL_INIT *Out);

// 启用前的三条只读核对。顺序固定，先命中的那条就是结果。
#define RKG_DISP_MPO_OPEN_OK      0u   // 可以启用
#define RKG_DISP_MPO_OPEN_WIN_EN  1u   // 窗口已经开着：它可能正在取数
#define RKG_DISP_MPO_OPEN_PD      2u   // ESMART 电源域关着：写了读不回
#define RKG_DISP_MPO_OPEN_IDS     3u   // 读通道号与同总线的桌面窗口相同（重叠）：桌面正在取数，本驱动不改它的号
#define RKG_DISP_MPO_OPEN_PARAM   4u   // 入参为空

typedef struct _RKG_DISP_MPO_OPEN_IN {
  uint32_t WinEn;       // 叠加窗口 REGION0_CTRL 的 WIN_EN 位，1 = 开着
  uint32_t SysPdCtrl;   // SYS_PD_CTRL 整字，bit7 = 1 表示关电
  uint32_t SysStatus0;  // SYS_STATUS0 整字，bit15 = 1 表示关电
  uint32_t DeskBus;     // 桌面窗口的总线与两个读通道号
  uint32_t DeskYrgbId;
  uint32_t DeskUvId;
  uint32_t OverBus;     // 叠加窗口的总线与两个读通道号
  uint32_t OverYrgbId;
  uint32_t OverUvId;
} RKG_DISP_MPO_OPEN_IN, *PRKG_DISP_MPO_OPEN_IN;

// 返回 RKG_DISP_MPO_OPEN_*。只判三条，不读硬件、不写寄存器。
uint32_t RkgDispCalcMpoPoolOpen(const RKG_DISP_MPO_OPEN_IN *In);

// =====================================================================================================================
// Cluster 窗口的写表（线性）
// =====================================================================================================================
// 为什么放纯头：打开与关闭一个线性 Cluster 的写清单是"块内偏移 + 掩码 + 值"的算术，电源核对只看 SYS_STATUS0
// 的四位；都不访问硬件，放这里就能按开发板的读数逐笔核对（test/disp/mpo_cluster.c 的 M10）。写与提交归调用方。
// Cluster 窗口的寄存器事实 [EXT-VOP]。
//
// Cluster 块内的偏移与 Esmart 不同（Esmart 的见 dispout_regs.h 的 RKG_DISP_WIN_*_OFF）：
//   读通道号在 CTRL2（[3:0] YRGB、[8:5] UV），总线号在 CLUSTER_CTRL bit13，行距 VIR 在 +0x18，MST 在 +0x10。
#define RKG_DISP_MPO_CL_CTRL0_OFF        0x0000u    // bit0 窗口使能、[5:1] 格式、bit14 RB 交换
#define RKG_DISP_MPO_CL_CTRL1_OFF        0x0004u    // [13:12] 水平缩放模式、[15:14] 垂直缩放模式
#define RKG_DISP_MPO_CL_CTRL2_OFF        0x0008u    // 读通道号
#define RKG_DISP_MPO_CL_YRGB_MST_OFF     0x0010u
#define RKG_DISP_MPO_CL_VIR_OFF          0x0018u    // 行距（32 位字）
#define RKG_DISP_MPO_CL_ACT_INFO_OFF     0x0020u
#define RKG_DISP_MPO_CL_DSP_INFO_OFF     0x0024u
#define RKG_DISP_MPO_CL_DSP_ST_OFF       0x0028u
#define RKG_DISP_MPO_CL_SCL_FACTOR_OFF   0x0030u
#define RKG_DISP_MPO_CL_TRANS_OFF        0x003Cu    // TRANSFORM_OFFSET，线性写 0；AFBC 写两个块内偏移
#define RKG_DISP_MPO_CL_AFBCD_OFF        0x006Cu    // AFBCD_CTRL；bit7 行缓冲半块，线性也要写 1
#define RKG_DISP_MPO_CL_CTRL_OFF         0x0100u    // CLUSTER_CTRL

// WIN_CTRL0：格式（[5:1]）与 RB 交换（bit14）。线性 Cluster 不写 CSC 与 Y2R/R2Y（RGB 不经色度转换）。
#define RKG_DISP_MPO_CL_FMT_MASK         0x0000003Eu
#define RKG_DISP_MPO_CL_FMT_SHIFT        1u         // 字段在 [5:1]，写表的值要预先左移一位
#define RKG_DISP_MPO_CL_RB_SWAP_MASK     0x00004000u
// WIN_CTRL1：两个缩放模式位（1 = 放大、2 = 缩小；横向放大没有滤波位——bit17 保留，硬件固定双三次 [TRM]；
// bit16、bit18、bit19 是三个 "Bilinear2" 模式位，写 0 取双线性），横向放大的双三次系数由 [3:2] `bic_coe_sel` 选
// （0 PRECISE、1 SPLINE、2 CATROM、3 MITCHELL）[参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:13721-13795]；
// 竖向隔行取位在 bit28（隔 1 行取）与 bit29（隔 3 行取）
// [网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-6.1/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c（rk3568_cluster0_win_scl 的 vsd_ygt2/ygt4 字段）]。
#define RKG_DISP_MPO_CL_CTRL1_MASK       0x0000F000u
// [3:2] 的双三次系数每次都写 0（PRECISE）：横向放大的滤波由硬件固定为双三次，系数不做开关，照厂商内核每次写
// `bic_coe_sel = 0` [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:3759]。不盖这一位时寄存器停在复位值
// 或上一次留下的取值，画面按那一档系数插值。
#define RKG_DISP_MPO_CL_CTRL1_BIC_COE    0x0000000Cu
#define RKG_DISP_MPO_CL_CTRL1_GT2        0x10000000u
#define RKG_DISP_MPO_CL_CTRL1_GT4        0x20000000u
// WIN_CTRL2：读通道号 [3:0] YRGB、[8:5] UV（bit4 不属于任何字段，不盖）。
#define RKG_DISP_MPO_CL_CTRL2_MASK       0x000001EFu
// CLUSTER_CTRL：bit0 使能、bit1 AFBC（线性清 0）、[7:4] 行缓冲模式（写 0，主线只在 90°/270° 旋转时才写别的）、
// bit13 总线号。
#define RKG_DISP_MPO_CL_CTRL_MASK        0x000020F3u
#define RKG_DISP_MPO_CL_ENABLE           0x00000001u
#define RKG_DISP_MPO_CL_BUS_SHIFT        13u           // CLUSTER_CTRL bit13 总线号（线性与 AFBC 的 Cluster 写表共用）

// AFBCD_CTRL bit7 是行缓冲的分块模式：0 = 全块，一条尾 16 行；1 = 半块，一条尾 8 行。
// 主线在进 AFBC 分支之前对 Cluster 窗口无条件写这一位，非 90°/270° 旋转返回 1；厂商内核的注释写明
// "rk3588 should set half_block_en to 1 in line and tile mode"。线性的 Cluster 只靠这一位决定行缓冲怎么切，
// 停在复位值 0 时每 16 行只有前 8 行有内容、后 8 行是黑的（开发板实测）[DSP-MPO-AFBC]。
// 掩码只盖 bit7：同一个寄存器里的 AFBC 格式码、RB/UV 交换、块拆分、PLD 偏移都是 AFBC 分支自己的位。
#define RKG_DISP_MPO_CL_HALF_BLOCK_MASK  0x00000080u
#define RKG_DISP_MPO_CL_HALF_BLOCK_VAL   0x00000080u

// 电源状态：SYS_STATUS0（0x060）bit8～11 是 CLUSTER0～3，0 = 已上电；CLUSTER0 是父域，
// 开 CLUSTER1～3 之前先核对它 [EXT-VOP]。
// 位号不能按窗口编号算（CLUSTER2 编号 6 但位是 bit10），换算在 dispout_mpo_calc.c 查表。
#define RKG_DISP_MPO_CL_PD_PARENT_BIT    8u

// 缩放上限 4 倍（Esmart 是 8）[EXT-VOP]。
#define RKG_DISP_MPO_CL_SCALE_MAX        4u

// 打开一个线性 Cluster 的写清单：13 笔，WIN_EN 放最后（照 Esmart 写表的做法）。
#define RKG_DISP_MPO_CL_WRITES           13u

// 一个平面要写到 Cluster 窗口的全部输入。窗口是 CLUSTER0～3（CLUSTER0 归 VP0，目标 2 的桌面用它）；总线号不收
// 输入——窗口挂在哪条总线是接线定的（CLUSTER0、CLUSTER1 总线 0，CLUSTER2、CLUSTER3 总线 1），按窗口推导，不靠调用方传。
// 目标矩形整个要在屏内（桌面窗口不裁剪，与 Esmart 叠加平面的裁剪写表不同）。
// SysStatus0 是 SYS_STATUS0 的整字现值，打开前先核对电源位。
typedef struct _RKG_DISP_MPO_CL_IN {
  uint32_t Window;        // RKG_DISP_WIN_CLUSTER0/1/2/3
  uint32_t Format;        // 分配格式，D3DDDIFMT_*（21、22、32 三种放行，与 Esmart 表同一张映射）
  uint32_t YrgbId;        // 读通道号 YRGB（0x1～0xE；CLUSTER0 2、CLUSTER1 6、CLUSTER2 2、CLUSTER3 6）
  uint32_t UvId;          // 读通道号 UV（0x1～0xE；CLUSTER0 3、CLUSTER1 7、CLUSTER2 3、CLUSTER3 7）
  uint32_t Pitch;         // 行距（字节），VIR 写 Pitch ÷ 4
  uint32_t ScreenW;       // 本口有效区宽，目标矩形按它核对
  uint32_t ScreenH;
  int32_t  SrcLeft;       // 源矩形（分配内的像素坐标，非负）
  int32_t  SrcTop;
  int32_t  SrcRight;
  int32_t  SrcBottom;
  int32_t  DstLeft;       // 目标矩形（源模式内的像素坐标，非负、右下不出屏）
  int32_t  DstTop;
  int32_t  DstRight;
  int32_t  DstBottom;
  uint64_t Pa;            // 分配首地址；扫描地址 = Pa + SrcTop × 行距 + SrcLeft × 4（桌面窗口传 0 起点）
  uint32_t SysStatus0;    // SYS_STATUS0 整字现值，电源核对用
  uint32_t Skip;          // 竖向隔行取档位（RKG_DISP_SCALE_SKIP_*）：WIN_CTRL1 的 bit28/bit29 与竖向因子跟着变；
                          // 0 = 不隔行取（叠加窗口与 1:1 的桌面；桌面写表按缩放计划传入）
  uint32_t BufW;          // 分配宽高（像素）：非 0 时源矩形必须在分配之内；0 = 调用方保证（桌面窗口整幅扫）
  uint32_t BufH;
  uint32_t CscWrite;      // 1 = WIN_CTRL0 的 R2Y 与 CSC 按下面两项写（叠加窗口）；0 = 不写这几位
                          // （桌面窗口的转换位由桌面整张表并入，RkgDispCalcWinTableYuv）
  uint32_t Encoding;      // 本口的线路编码（RKG_DISP_WIRE_*）；CscWrite = 1 时用
  uint32_t Csc;           // CSC 模式（RKG_DISP_CSC_*）；CscWrite = 1 且编码非 RGB 时用
} RKG_DISP_MPO_CL_IN, *PRKG_DISP_MPO_CL_IN;

// 结果。
#define RKG_DISP_MPO_CL_OK          0u   // 表已填好
#define RKG_DISP_MPO_CL_REJ_PARAM   1u   // 入参或输出为空
#define RKG_DISP_MPO_CL_REJ_WINDOW  2u   // 窗口不是 CLUSTER0～3
#define RKG_DISP_MPO_CL_REJ_FORMAT  3u   // 格式不是 32 位 RGB 三种
#define RKG_DISP_MPO_CL_REJ_POWER   4u   // 电源域核对不过（父域还是本域见 Plan->Power）
#define RKG_DISP_MPO_CL_REJ_RECT    5u   // 源矩形左上为负、宽高不为正、超过 4096×4320，或屏宽高为 0
#define RKG_DISP_MPO_CL_REJ_OUT     6u   // 目标矩形左上为负、宽高不为正，或右下越过屏
#define RKG_DISP_MPO_CL_REJ_PITCH   7u   // 行距为 0、不是 4 的倍数，或装不下一行
#define RKG_DISP_MPO_CL_REJ_PA      8u   // 地址为 0、没页对齐，或最后一行越过 4 GiB
#define RKG_DISP_MPO_CL_REJ_IDS     9u   // 读通道号为 0 或大于 0xE，或两个号相同
#define RKG_DISP_MPO_CL_REJ_SCALE  10u   // 倍率超出 1/4～4
#define RKG_DISP_MPO_CL_REJ_LAYOUT 11u   // 源矩形越出分配（线性给了分配宽高时与 AFBC 都判），或 AFBC 隔行取时源的顶边不合取行步长

// 电源子结论（REJ_POWER 时写进 Plan->Power，日志按它写是父域还是本域）。
#define RKG_DISP_MPO_CL_PD_OK      0u   // 都开着
#define RKG_DISP_MPO_CL_PD_PARAM   1u   // 窗口不是 CLUSTER0～3
#define RKG_DISP_MPO_CL_PD_PARENT  2u   // 父域 CLUSTER0 关着
#define RKG_DISP_MPO_CL_PD_SELF    3u   // 本窗口的电源域关着

// 写表的结果。字段口径与 RKG_DISP_MPO_WIN_PLAN 相同。
typedef struct _RKG_DISP_MPO_CL_PLAN {
  uint32_t            Result;                      // RKG_DISP_MPO_CL_*
  uint32_t            Power;                       // RKG_DISP_MPO_CL_PD_*
  uint32_t            Writes;                      // 笔数（成功时 13）
  RKG_DISP_WIN_WRITE  W[RKG_DISP_MPO_CL_WRITES];   // 写表，按写入顺序
  uint32_t            SrcW;                        // 源宽高（无裁剪，与入参一致）
  uint32_t            SrcH;
  uint32_t            DstW;
  uint32_t            DstH;
  uint32_t            Mst;       // 扫描地址 = Pa（桌面窗口无源偏移）
  uint32_t            Vir;       // WIN_VIR 的整字
  uint32_t            ActInfo;
  uint32_t            DspInfo;
  uint32_t            DspSt;
  uint32_t            SclFactor; // WIN_SCL_FACTOR_YRGB 的整字
  uint32_t            Ctrl1;     // WIN_CTRL1 缩放模式位的整字
  uint32_t            Ctrl2;     // WIN_CTRL2 的整字
  uint32_t            ClCtrl;    // CLUSTER_CTRL 的整字
  uint32_t            FormatCode;
  uint32_t            RbSwap;    // 1 = WIN_CTRL0 的 RB 交换位要置
} RKG_DISP_MPO_CL_PLAN, *PRKG_DISP_MPO_CL_PLAN;

// =====================================================================================================================
// Cluster 窗口的 AFBC 写表
// =====================================================================================================================
// 与上面线性表同一块寄存器，多出 AFBC 解码的七个（块内偏移；`AFBCD_CTRL` 那一笔线性表已经在写）。
// 只算不写，写与提交归调用方。AFBC 写清单的寄存器、掩码与取值 [DSP-MPO-AFBC]；
// Cluster 窗口的寄存器事实 [EXT-VOP]。
#define RKG_DISP_MPO_CL_AFBC_OUT_CTRL_OFF 0x0050u   // AFBCD_OUTPUT_CTRL：bit4 关自动门控，AFBC 时写 1
#define RKG_DISP_MPO_CL_AFBC_ROTATE_OFF   0x0054u   // AFBCD_ROTATE_MODE：[3:0] 旋转与两个翻转位，本驱动写 0
#define RKG_DISP_MPO_CL_HDR_PTR_OFF       0x0058u   // AFBCD_HDR_PTR：缓冲基址，与 WIN_YRGB_MST 同值（每帧两笔之一）
#define RKG_DISP_MPO_CL_AFBC_VIRW_OFF     0x005Cu   // AFBCD_VIR_WIDTH：[31:16] 超块列数、[15:0] 头表行距（按分配宽）
#define RKG_DISP_MPO_CL_AFBC_PICSZ_OFF    0x0060u   // AFBCD_PIC_SIZE：与 WIN_ACT_INFO 同值
#define RKG_DISP_MPO_CL_AFBC_PICOFF_OFF   0x0064u   // AFBCD_PIC_OFFSET：源 x | (源 y << 16)
#define RKG_DISP_MPO_CL_AFBC_DSPOFF_OFF   0x0068u   // AFBCD_DSP_OFFSET：目标 x | (目标 y << 16)，与 WIN_DSP_ST 同值

// 掩码与取值。AFBCD_OUTPUT_CTRL 只有 bit4 归本驱动；ROTATE_MODE 的 [3:0] 是旋转与两个翻转位；
// AFBCD_CTRL 的 [10:2] 是 AFBC 格式码 [6:2]、行缓冲半块 bit7、块拆分 bit8 与 bit9、bit10（后三位本驱动写 0）。
#define RKG_DISP_MPO_CL_AFBC_GATE_MASK    0x00000010u
#define RKG_DISP_MPO_CL_AFBC_GATE_VAL     0x00000010u
#define RKG_DISP_MPO_CL_AFBC_ROTATE_MASK  0x0000000Fu
#define RKG_DISP_MPO_CL_AFBC_CTRL_MASK    0x000007FCu
#define RKG_DISP_MPO_CL_AFBC_ENABLE       0x00000002u   // CLUSTER_CTRL bit1，AFBC 使能

// 超块边长 16 像素。分配的超块列数 Wb = ⌈缓冲宽 ÷ 16⌉、行距 = Wb × 64 字节始终按分配换算，不随源矩形改变，
// 不收调用方的行距（内核核对分配时算的是同一个算式，两处算出来必须相同）。按源矩形算的只有 AFBCD_VIR_WIDTH 的
// [31:16]（超块列数 = ⌈(源宽 + 源左 ÷ 16 的余数) ÷ 16⌉）与两个块内偏移。
#define RKG_DISP_MPO_CL_AFBC_BLOCK        16u

// 线性格式码（WIN_CTRL0 的 [5:1]）与 AFBC 格式码（AFBCD_CTRL 的 [6:2]）。
// AFBC 格式码里 bit4 是 YTR 色度变换：本驱动只认带 YTR 的那一种修饰符（`RKG_SURF_MOD_AFBC` =
// 0x0800000000000051），因此恒置。
#define RKG_DISP_MPO_CL_FMT_ARGB8888      0u
#define RKG_DISP_MPO_CL_FMT_XRGB101010    3u
#define RKG_DISP_MPO_CL_AFBC_CODE_ARGB8888    5u
#define RKG_DISP_MPO_CL_AFBC_CODE_ARGB2101010 2u
#define RKG_DISP_MPO_CL_AFBC_CODE_YTR     0x10u

// 10 位的两种内核格式（21、22、32 用 dispout_regs.h 与上面核对那一节的常量）。31 只能配 AFBC 扫；
// 35 只会来自内核自建的线性标准分配，本表能算它，放不放行由翻页与核对按布局判。
#define RKG_DISP_MPO_FMT_A2B10G10R10      31u   // D3DDDIFMT_A2B10G10R10 [SDK: shared/d3dukmdt.h]
#define RKG_DISP_MPO_FMT_A2R10G10B10      35u   // D3DDDIFMT_A2R10G10B10 [SDK: shared/d3dukmdt.h]

// 打开的写清单 20 笔：线性表的 13 笔里 `AFBCD_CTRL` 那一笔并进 AFBC 格式码，加解码的七个寄存器。
// 使能笔仍在最后（`CLUSTER_CTRL` 倒数第二、`WIN_CTRL0` 的 bit0 倒数第一），与线性表同一套做法。
#define RKG_DISP_MPO_CL_AFBC_WRITES       20u

#define RKG_DISP_MPO_CL_VIR_MASK          0x0000FFFFu

// AFBC 写表的输入。窗口、格式、读通道号、地址、电源与隔行取的口径同上面的线性表；
// 缓冲宽高取分配，源矩形可以取分配内的一块，只要求在分配之内（右下不要求落在超块边界）。
typedef struct _RKG_DISP_MPO_CL_AFBC_IN {
  uint32_t Window;        // RKG_DISP_WIN_CLUSTER0/1/2/3（CLUSTER0 归 VP0，目标 2 的桌面用它）
  uint32_t Format;        // 分配格式，D3DDDIFMT_*（21、22、32、31、35 放行）
  uint32_t YrgbId;        // 读通道号 YRGB（0x1～0xE，与线性表同一张表）
  uint32_t UvId;          // 读通道号 UV
  uint32_t BufW;          // AFBC 分配的缓冲宽（像素）
  uint32_t BufH;          // 缓冲高
  int32_t  SrcLeft;       // 源矩形左上角（分配内的像素坐标）
  int32_t  SrcTop;
  uint32_t SrcW;          // 窗口的源宽高（像素）
  uint32_t SrcH;
  uint32_t ScreenW;       // 本口有效区宽高，目标矩形按它核对
  uint32_t ScreenH;
  int32_t  DstLeft;       // 目标矩形（源模式内的像素坐标，非负、右下不出屏）
  int32_t  DstTop;
  int32_t  DstRight;
  int32_t  DstBottom;
  uint64_t Pa;            // AFBC 缓冲基址（超块头的起点）
  uint32_t SysStatus0;    // SYS_STATUS0 整字现值，电源核对用
  uint32_t Skip;          // 竖向隔行取档位（RKG_DISP_SCALE_SKIP_*），口径同线性表
  uint32_t CscWrite;      // 三项口径同线性表的 CscWrite、Encoding、Csc
  uint32_t Encoding;
  uint32_t Csc;
} RKG_DISP_MPO_CL_AFBC_IN, *PRKG_DISP_MPO_CL_AFBC_IN;

// AFBC 写表的结果。字段口径与 RKG_DISP_MPO_CL_PLAN 相同，多出 AFBC 解码的几个整字。
typedef struct _RKG_DISP_MPO_CL_AFBC_PLAN {
  uint32_t            Result;                      // RKG_DISP_MPO_CL_*
  uint32_t            Power;                       // RKG_DISP_MPO_CL_PD_*
  uint32_t            Writes;                      // 笔数（成功时 20）
  RKG_DISP_WIN_WRITE  W[RKG_DISP_MPO_CL_AFBC_WRITES];   // 写表，按写入顺序
  uint32_t            BufW;      // 缓冲宽高（与源宽高相等）
  uint32_t            BufH;
  uint32_t            SrcW;      // 源宽高
  uint32_t            SrcH;
  uint32_t            DstW;      // 目标宽高
  uint32_t            DstH;
  uint32_t            TileW;     // 超块列数 ⌈(源宽 + 源左的块内偏移) ÷ 16⌉（AFBCD_VIR_WIDTH 的 [31:16]）
  uint32_t            Mst;       // 扫描地址 = Pa
  uint32_t            Vir;       // WIN_VIR 的整字 = Wb × 16（= 行距 ÷ 4，Wb 按分配宽算）
  uint32_t            ActInfo;
  uint32_t            DspInfo;
  uint32_t            DspSt;
  uint32_t            SclFactor; // WIN_SCL_FACTOR_YRGB 的整字
  uint32_t            Ctrl1;     // WIN_CTRL1 缩放模式位的整字
  uint32_t            Ctrl2;     // WIN_CTRL2 的整字
  uint32_t            ClCtrl;    // CLUSTER_CTRL 的整字（bit0、bit1 与总线号）
  uint32_t            FormatCode;   // WIN_CTRL0 的线性格式码（0 或 3）
  uint32_t            RbSwap;       // 1 = WIN_CTRL0 的 RB 交换位要置
  uint32_t            AfbcCode;     // AFBCD_CTRL 的格式码（含 YTR，5|0x10 或 2|0x10）
  uint32_t            VirWidth;     // AFBCD_VIR_WIDTH 的整字：超块列数在 [31:16]、头表行距在 [15:0]
  uint32_t            PicSize;      // AFBCD_PIC_SIZE 的整字
  uint32_t            PicOffset;    // AFBCD_PIC_OFFSET：源 x | (源 y << 16)
  uint32_t            TransformOffset;  // TRANSFORM_OFFSET：块内 x | (块内 y << 16)
  uint32_t            DspOffset;    // AFBCD_DSP_OFFSET 的整字
} RKG_DISP_MPO_CL_AFBC_PLAN, *PRKG_DISP_MPO_CL_AFBC_PLAN;

// =====================================================================================================================
// 多平面翻页：桌面与叠加平面一笔提交（最多两个叠加平面，按窗口类别与分配的布局选写表）
// =====================================================================================================================
// 每口最多三个平面：层 0 是桌面，写到池里的桌面窗口（缺省 Esmart；DeskCluster 开着时是 CLUSTER1/CLUSTER2）；
// 层 1、层 2 是叠加平面，写到这一次调用分派的窗口（RkgDispCalcMpoAssign 的 Win 与 Item，不按层号固定取）。
// 叠加平面的窗口写表按窗口类别与分配的布局选：
//   Esmart 窗口只有线性一张：12 笔（RkgDispCalcMpoWindowWrites）；
//   Cluster 窗口按布局二选一：线性用 13 笔（RkgDispCalcMpoClusterOpenWrites），AFBC 用 20 笔
//   （RkgDispCalcMpoClusterAfbcWrites，缓冲宽高取分配记录的宽高）。两张都拿入参里的 SYS_STATUS0 实值做
//   电源核对，各自再接混合器四笔。
// 布局只有 Cluster 窗口扫得了 AFBC：Esmart 窗口遇到 AFBC 的平面整次拒绝并写原因（窗口、布局与平面）。
// 这里把桌面与各叠加平面排到一张清单：
//   1. 写清单：第 0 笔是桌面窗口的 MST（Esmart 在 +0x14、Cluster 在 +0x10，按桌面窗口的类别取），后面先排
//      这一笔要关的窗口（CloseWin，按窗口关），再按层 1、层 2 依次接各叠加平面的窗口写表与混合器四笔，最后是
//      桌面窗口的混合器。翻页本体的桌面写点写第 0 笔的同一个寄存器、同一个值，所以整张清单由同一笔 CFG_DONE
//      提交，硬件看到的次序是先关窗、再写各层、最后桌面地址 [DSP-SCAN-CURS]；
//   2. 拒绝：任一条不合就整次拒绝，写清单 0 笔，一个寄存器都不写。拒绝要能说出是哪个平面、哪个字段、取值多少，
//      其中 RKG_DISP_MPO_WIN_REJ_RECT 一个码盖住四种字段错，靠 RkgDispCalcMpoWinRejectField 从入参分辨。
// 为什么排成一张表：桌面与叠加的内容必须同一帧生效（分两笔提交时叠加平面晚一帧出现），而写清单的偏移、掩码与
// 取值要能在主机上逐笔核对（test/disp/mpo_flip.c 的 M7 flip）。
#define RKG_DISP_MPO_FLIP_OVERLAYS  2u    // 每口最多两个叠加平面（层 1 与层 2）
// 61 笔：桌面地址 1 + 桌面混合器 4 + 两个叠加平面各（AFBC Cluster 20 + 混合器 4 + Cluster 自己的混合级 4）。
// 取最坏的类别组合：第一个口缺省布局的两个叠加窗口 CLUSTER3、CLUSTER2 都可以按 AFBC 打开；线性 Cluster 13 笔、
// Esmart 12 笔（YUV 14 笔）都比 AFBC 少。关窗的笔挤不进这张最坏组合：池里只有两个叠加窗口，两个都写着的时候没有
// 窗口可关，只关不写时最多 1 + 2 × 2 + 4 = 9 笔。宏的参数在这里展开不了，按 61 写死，与写表的关系在文件末尾用
// 编译期断言钉住。上面这条不变式只在调用方按池分派窗口时成立；排表函数不依赖它：每一段（关窗、各层写表、各层
// 混合器、Cluster 混合级、桌面混合器）追加之前都核一次余量，装不下就按 RKG_DISP_MPO_FL_FULL 整次拒绝。
#define RKG_DISP_MPO_FLIP_WRITES  61u

// 拒绝的原因。同一个原因只写第一次、之后只计数由调用方做。
#define RKG_DISP_MPO_FL_OK        0u   // 写清单已填好（Count = 1 + 各叠加平面的写表笔数 + 混合器笔数）
#define RKG_DISP_MPO_FL_PARAM     1u   // 入参、输出或平面表为空
#define RKG_DISP_MPO_FL_NO_PLANE  2u   // 这次没有要写或要关的叠加层（只换桌面的翻页不走本表）
#define RKG_DISP_MPO_FL_COUNT     3u   // 平面数超过本口放行的平面数（开关 0、探测档、池只有一个平面）
#define RKG_DISP_MPO_FL_WINDOW    4u   // 池里对不上叠加窗口，或平面给的窗口不是池里那个
#define RKG_DISP_MPO_FL_LAYER     5u   // 层号越过本口放行的平面数、同一层出现两次，或写表的槽与层号对不上
#define RKG_DISP_MPO_FL_WINPLAN   6u   // 窗口写表拒绝（细分字段见 RKG_DISP_MPO_WF_*）
#define RKG_DISP_MPO_FL_MIXER     7u   // 混合器写表算不出来（混合值不是 0/1，或偏移不是 0x650 起每 0x10 一组）
#define RKG_DISP_MPO_FL_SOURCE    8u   // 源号越界
#define RKG_DISP_MPO_FL_CONTEXT   9u   // 平面没有上下文数据（段号与段内地址）
#define RKG_DISP_MPO_FL_DISABLED  10u  // 叠加平面没开（关窗口见"关平面与平面数变化"一节）
#define RKG_DISP_MPO_FL_SWITCH    11u  // 模式切换（上下文数 0）里带叠加平面：叠加平面只在每帧翻页里接受
#define RKG_DISP_MPO_FL_RECORD    12u  // 分配记录读不到或没填
#define RKG_DISP_MPO_FL_RANGE     14u  // 段号不是第 2 段，或段地址换算不出可用的 PA
#define RKG_DISP_MPO_FL_PROBE     15u  // 探测档（Mpo = 2）只放行单平面
#define RKG_DISP_MPO_FL_PORT      16u  // 口这时收不了翻页（没接管、没点亮），或翻页本体拒了层 0 的地址
#define RKG_DISP_MPO_FL_AFBC      17u  // 叠加平面的分配是 AFBC，而它的窗口是 Esmart（Esmart 只扫线性）
#define RKG_DISP_MPO_FL_FULL      18u  // 写清单装不下这一段的笔（Value 是排进这一段需要的总笔数，容量 RKG_DISP_MPO_FLIP_WRITES）
#define RKG_DISP_MPO_FL_MAX       19u  // 原因码个数（调用方按它 + 字段码开计数格）

// 拒绝的字段码：写表的 11 条拒绝码与两个与分配有关的条，逐字段分辨。日志按 RkgDispCalcMpoWinFieldName 写名字。
#define RKG_DISP_MPO_WF_NONE      0u
#define RKG_DISP_MPO_WF_WINDOW    1u    // 窗口编号不是 Esmart0～3
#define RKG_DISP_MPO_WF_FORMAT    2u    // 格式不是 21、22、32 三种 32 位 RGB
#define RKG_DISP_MPO_WF_SRC_LEFT  3u    // 源矩形左边为负
#define RKG_DISP_MPO_WF_SRC_TOP   4u    // 源矩形上边为负，或隔行取时源的顶边不合取行步长
#define RKG_DISP_MPO_WF_SRC_W     5u    // 源宽不为正
#define RKG_DISP_MPO_WF_SRC_H     6u    // 源高不为正
#define RKG_DISP_MPO_WF_SRC_MAX   7u    // 源宽或高超过 4096×4320
#define RKG_DISP_MPO_WF_SCREEN    8u    // 本口有效区为 0（模式没提交）
#define RKG_DISP_MPO_WF_DST       9u    // 目标矩形整块在屏幕外
#define RKG_DISP_MPO_WF_CLIP      10u   // 裁剪后源或目标小于 4×4
#define RKG_DISP_MPO_WF_PITCH     11u   // 行距为 0、不是 4 的倍数，或装不下一行
#define RKG_DISP_MPO_WF_PA        12u   // 扫描地址为 0、没页对齐，或越过 4 GiB
#define RKG_DISP_MPO_WF_IDS       13u   // YRGB 读通道号为 0 或大于 0xE
#define RKG_DISP_MPO_WF_IDS_UV    14u   // UV 读通道号为 0 或大于 0xE
#define RKG_DISP_MPO_WF_IDS_SAME  15u   // 同一个窗口的两个读通道号相同
#define RKG_DISP_MPO_WF_SCALE     16u   // 倍率超出 1/8～8（Value 是 12 位小数的因子）
#define RKG_DISP_MPO_WF_ODD       17u   // 降采样时源宽是奇数
#define RKG_DISP_MPO_WF_ALLOC     18u   // 分配记录与平面的源矩形不符（Value 是 RKG_DISP_DFLIP_R_* 或源宽）
#define RKG_DISP_MPO_WF_BLEND     19u   // 叠加平面的混合值不是 0（不透明）或 1（预乘 Alpha），Value 是混合值
#define RKG_DISP_MPO_WF_FLIP      20u   // Cluster 窗口带翻转（线性的翻转位在 AFBC 解码寄存器里，用不上）
#define RKG_DISP_MPO_WF_POWER     21u   // Cluster 窗口的电源域核对不过（Value 是 RKG_DISP_MPO_CL_PD_*）
#define RKG_DISP_MPO_WF_LAYOUT    22u   // 平面的布局不是线性，而它的窗口只能扫线性（Value 是布局值 1 = AFBC）
#define RKG_DISP_MPO_WF_CHROMA_OFFSET 23u // 半平面 YUV 平面的色度起点为 0（Value 是色度起点，即 0）
#define RKG_DISP_MPO_WF_COLOR_SPACE 24u  // YUV 平面的颜色空间取不到矩阵（Value 是颜色空间或本源的输出色彩空间）
#define RKG_DISP_MPO_WF_MAX       25u

// 写表被拒时的字段与取值：按 RkgDispCalcMpoWindowWrites 的判序从入参分辨是哪一条。回字段码（WF_NONE = 说不清）。
// Out 允许为空。Value 是那个字段的取值：矩形按有符号整数，地址与因子按低 32 位。
uint32_t RkgDispCalcMpoWinRejectField(const RKG_DISP_MPO_WIN_IN *In, uint32_t Result, uint32_t *Field, int32_t *Value);

// 字段码的固定英文名（日志行用）。不认识的值返回 "unknown"。
const char *RkgDispCalcMpoWinFieldName(uint32_t Field);

// 一次多平面提交的输入。DeskPa 是层 0 的 PA（翻页本体要写的那个值），这次没提层 0 或层 0 关着时写 0：
// 桌面地址不动，清单第 0 笔留空。Over/Over2 是层 1、层 2 两个叠加平面的窗口写表输入（窗口取分派结果）；SysStatus0 是
// SYS_STATUS0 的整字现值，Cluster 叠加平面的写表拿它做电源核对。
// 一层这次开着时 Layer（或 Layer2）写它的层号，OverWin/Over2Win 与两个混合器偏移取分派的结论；没提或关着时 Layer 写 0
// （窗口编号可能是 CLUSTER0，所以判"这一层开着没有"不看 OverWin 是不是 0），
// 清单里没有这一层的笔。提了而关着的层的 CloseMask 位置位（只用于记这一层关掉了）；这次要关的窗口在 CloseWin 里
// 按窗口给，清单把它们排在各个平面之前。没提的层照旧显示，写点不动它。
typedef struct _RKG_DISP_MPO_FLIP_IN {
  uint32_t            Port;
  uint32_t            Planes;       // 系统给的平面数
  uint32_t            MaxPlanes;    // 本口放行的平面数（RkgDispCalcMpoLimits 的 CheckPlanes）
  uint32_t            PoolPlanes;   // 本口池的平面数（0～3）
  uint32_t            Layer;        // 层 1 叠加平面的层号（这次开着时是 1，否则 0）
  uint32_t            Layer2;       // 层 2 叠加平面的层号（这次开着时是 2，否则 0）
  uint32_t            CloseMask;    // 这次提了而关着的叠加层（位 0 = 层 1、位 1 = 层 2）：写点据此记"这一层关掉了"
  uint32_t            CloseWin[RKG_DISP_MPO_FLIP_OVERLAYS];   // 这一笔要关的窗口（按窗口，不按层）：由
                                    // RkgDispCalcMpoAssign 的 Close 给，调用方滤掉已经关着的窗口；编号可以是 CLUSTER0，
                                    // 有没有看 CloseOn。关窗的笔排在各个平面之前，同一个窗口不会既写又关
  uint32_t            CloseOn;      // 位 0/1 = CloseWin[0]/CloseWin[1] 是有效的窗口编号
  uint32_t            DeskWin;      // 池的桌面窗口（RKG_DISP_WIN_*）
  uint32_t            OverWin;      // 层 1 分到的叠加窗口（可以是 CLUSTER0；这一层这次开着时有效，看 Layer）
  uint32_t            Over2Win;     // 层 2 分到的叠加窗口（可以是 CLUSTER0；这一层这次开着时有效，看 Layer2）
  uint32_t            OverMixerOff; // 层 1 叠加窗口的混合器偏移（本口首槽为 0，不经混合器）
  uint32_t            Over2MixerOff;// 层 2 叠加窗口的混合器偏移
  uint32_t            OverBlend;    // 层 1 叠加平面的混合（RKG_DISP_MPO_BLEND_ALPHA 或 0）
  uint32_t            Over2Blend;   // 层 2 叠加平面的混合
  uint32_t            DeskMixerOff; // 桌面窗口的混合器偏移（池的 Desktop.MixerOff；0 = 桌面在本口首槽，不写）
  uint32_t            DeskBlend;    // 桌面窗口这一帧的混合（RkgDispCalcMpoDeskBlend 的结论）
  uint32_t            ScreenW;      // 本口有效区（目标矩形按它裁剪）
  uint32_t            ScreenH;
  uint64_t            DeskPa;       // 第 0 个平面的 PA
  uint32_t            SysStatus0;   // SYS_STATUS0 整字现值（Cluster 写表的电源核对）
  RKG_DISP_MPO_WIN_IN Over;         // 层 1 叠加平面的窗口写表输入
  RKG_DISP_MPO_WIN_IN Over2;        // 层 2 叠加平面的窗口写表输入（Layer2 = 0 时不读）
} RKG_DISP_MPO_FLIP_IN, *PRKG_DISP_MPO_FLIP_IN;

// 一个叠加平面的写表结果，按窗口类别与布局三选一读：IsCl = 0 读 E（Esmart，12 笔）；IsCl = 1 且 Afbc = 0 读 C
// （线性 Cluster，13 笔）；IsCl = 1 且 Afbc = 1 读 A（AFBC Cluster，20 笔）。*Kind 按同一套代号回三选一
// （叠加平面的写表 RkgDispMpoPlaneTable 与层 0 的写表 RkgDispMpoLayer0Table 共用）。
#define RKG_DISP_MPO_KIND_ESMART  0u
#define RKG_DISP_MPO_KIND_CL      1u
#define RKG_DISP_MPO_KIND_AFBC    2u
typedef union _RKG_DISP_MPO_OV_PLAN {
  RKG_DISP_MPO_WIN_PLAN     E;
  RKG_DISP_MPO_CL_PLAN      C;
  RKG_DISP_MPO_CL_AFBC_PLAN A;
} RKG_DISP_MPO_OV_PLAN, *PRKG_DISP_MPO_OV_PLAN;

// 一次多平面提交的写清单与结论。拒绝时 Count = 0，一个寄存器都不写。每层叠加平面一份结论（下标 0 = 层 1、
// 1 = 层 2）：Present = 1 的层，写点按 OvLayer/OvMst/OvPresentId 记待确认的编号与地址；Close = 1 的层由写点记成
// 关掉（关窗的笔已经在清单里）；两者都是 0 的层这次没提，写点不动它的窗口。OvPlan[i] 按类别与布局读：Esmart 的写表与裁剪几何
// 在 E，线性 Cluster 的在 C，AFBC Cluster 的在 A（中断确认只用 OvMst，几何供日志与单测）。
// Desk = 1 表示这次换桌面（第 0 笔是桌面地址）；0 时第 0 笔全 0，桌面地址不动。
typedef struct _RKG_DISP_MPO_FLIP {
  uint32_t              Result;      // RKG_DISP_MPO_FL_*
  uint32_t              Count;       // 写清单的笔数
  RKG_DISP_WIN_WRITE    W[RKG_DISP_MPO_FLIP_WRITES];
  uint32_t              Port;
  uint32_t              DeskWin;
  uint32_t              Desk;
  uint32_t              CloseWin[RKG_DISP_MPO_FLIP_OVERLAYS];   // 清单里关掉的窗口（编号可以是 CLUSTER0）
  uint32_t              CloseOn;     // 位 0/1 = CloseWin[0]/CloseWin[1] 是有效的窗口编号
  uint32_t              OvClose[RKG_DISP_MPO_FLIP_OVERLAYS];
  uint32_t              OvPresent[RKG_DISP_MPO_FLIP_OVERLAYS];
  uint32_t              OvLayer[RKG_DISP_MPO_FLIP_OVERLAYS];
  uint32_t              OvWin[RKG_DISP_MPO_FLIP_OVERLAYS];
  uint32_t              OvIsCl[RKG_DISP_MPO_FLIP_OVERLAYS];
  uint32_t              OvAfbc[RKG_DISP_MPO_FLIP_OVERLAYS];   // 1 = 这一层用的是 AFBC 的 Cluster 写表
  uint32_t              OvPath;       // 位 0/1 = 层 1/2 的源或目标矩形经路径映射或 ClipRect 改变，供几何日志判
  uint32_t              OvMst[RKG_DISP_MPO_FLIP_OVERLAYS];
  uint64_t              OvPresentId[RKG_DISP_MPO_FLIP_OVERLAYS];
  RKG_DISP_MPO_OV_PLAN  OvPlan[RKG_DISP_MPO_FLIP_OVERLAYS];
  uint32_t              Plane;       // 造成拒绝的平面序号（0 起）
  uint32_t              Layer;       // 造成拒绝的平面的层号（关窗口的清单写 RKG_DISP_MPO_LAYER_NONE）
  uint32_t              Field;       // 拒绝的字段（RKG_DISP_MPO_WF_*）
  int32_t               Value;       // 拒绝的取值
} RKG_DISP_MPO_FLIP, *PRKG_DISP_MPO_FLIP;

// 排一张多平面提交的写清单。返回 RKG_DISP_MPO_FL_*；Out 一定填好（拒绝时 Count 与 Result 说明原因）。
// 第 0 笔是桌面地址（DeskPa 为 0 时留空），第 1 笔起先排 CloseWin 里各窗口的关窗笔，再排各层的写表与混合器，
// 最后是桌面窗口的混合器。
// 只算不写：寄存器的写在 dispout_mpo.c 的 RkgDispMpoFlipEmit 里，提交由翻页本体发。
uint32_t RkgDispCalcMpoFlipTable(const RKG_DISP_MPO_FLIP_IN *In, RKG_DISP_MPO_FLIP *Out);

// 上面原因码的固定英文名（日志行用）。不认识的值返回 "unknown"。
const char *RkgDispCalcMpoFlipName(uint32_t Result);

// 只提层 0（不提叠加层）的翻页、本口有开着的叠加层时的写清单：桌面窗口的混合器四笔排在第 1～4 笔，第 0 笔留位
// （桌面地址归翻页本体写），与桌面地址同一笔 CFG_DONE 生效。Port 是本口，DeskMixerOff 是池的桌面混合器偏移
// （本口首槽为 0、不经混合器），DeskBlend 是 RkgDispCalcMpoDeskBlend 的结论。回笔数（1 + 4）。DeskMixerOff 为 0、
// DeskBlend 不是 0／RKG_DISP_MPO_BLEND_ALPHA／RKG_DISP_MPO_DESK_HIDDEN、偏移不在混合器那一组或 Port 越界时返回 0，
// Out 是空清单（Port = RKG_DISP_PORT_COUNT，一笔都不写）。Layer 记 0，写点据它不当成关窗口的清单。
uint32_t RkgDispCalcMpoDeskOnlyTable(uint32_t Port, uint32_t DeskMixerOff, uint32_t DeskBlend,
                                     RKG_DISP_MPO_FLIP *Out);

// =====================================================================================================================
// 关平面与平面数变化
// =====================================================================================================================
// 平面没开或平面数变少时，叠加窗口要关掉：窗口留着会停在最后一张叠加画面上，而且还在取数。
// 关窗口那一笔由窗口类别给：Esmart 用 RkgDispCalcMpoWinCloseWrites（2 笔：清 WIN_EN 与 UV 交换，再清 Y2R），
// Cluster 用 RkgDispCalcMpoClusterCloseWrites（2 笔清 WIN_CTRL0 与 CLUSTER_CTRL 的使能位）。
// 清单用多平面提交的同一个类型：翻页本体只认 RKG_DISP_MPO_FLIP，两张清单走同一个写点、同一笔 CFG_DONE。
// 第 0 笔留位（与多平面清单同一约定：桌面地址归翻页本体写），关窗口的笔从第 1 笔起。
#define RKG_DISP_MPO_CLOSE_WRITES  3u
#define RKG_DISP_MPO_LAYER_NONE    2u   // 关窗口的清单没有平面：层号没有别的取值，写点据此不记待确认的编号与地址

// 关一个口叠加窗口的输入：窗口编号（取自池、启用记录或翻页记录，编号可以是 CLUSTER0，有没有看 OverOn）、窗口所属
// 的口（写点按它判本口）与它 REGION0_CTRL 的现值。
typedef struct _RKG_DISP_MPO_CLOSE_IN {
  uint32_t OverWin;
  uint32_t OverOn;    // 1 = OverWin 是有效的窗口编号；0 = 没有窗口（一笔不写，不算失败）
  uint32_t Port;      // 窗口所属的口（写点 RkgDispMpoFlipEmit 按 Table->Port 判，写错口一笔都不写）
  uint32_t Ctrl;
} RKG_DISP_MPO_CLOSE_IN, *PRKG_DISP_MPO_CLOSE_IN;

// 排关窗口的清单。回笔数：窗口还开着（REGION0_CTRL 的 WIN_EN = 1）时 Esmart 3 笔（第 1 笔清 WIN_EN 与 UV 交换、
// 第 2 笔清 CTRL0 的 Y2R）、Cluster 3 笔（清两个使能位）；没有窗口（OverOn 为 0）、不是池认识的窗口、或已经关着时
// 0 笔，不算失败（调用方一笔不写，也不记拒绝）。窗口编号可以是 CLUSTER0（编号 0），所以"有没有窗口"看 OverOn。
// Out 一定填好。
// Port 取自调用方，照原样写进清单的 Port：清单不猜窗口属于哪个口。
uint32_t RkgDispCalcMpoCloseTable(const RKG_DISP_MPO_CLOSE_IN *In, RKG_DISP_MPO_FLIP *Out);

// ---- 复位时关掉全部叠加窗口 ----
// 超时恢复的两个阶段、停止设备（交回固件与重启设备都经它）与蓝屏画面都把两个口上还开着的叠加窗口关掉：复位之后系统按
// 只有主平面重新开始（超时恢复之后先发一次模式切换，再发只列层 0 的翻页；WDK 规定没列的平面照旧显示），驱动不关的话，
// 复位前开着的叠加窗口一直盖在桌面上（开发板实测：全屏游戏把应用放在层 1 的 CLUSTER3 上，超时恢复之后整屏黑，桌面一直
// 没有回来）。
// 每口六个候选：池启用记录的两格（MpoOverlayOn 为 1 时的 MpoOverlayWin）与两个源各两层的翻页记录（MpoFlipWin 的层 1、
// 层 2 与它的有效位 MpoFlipWinOn，只放进该源所在的那个口，取口与翻页写表同一个函数）。两份都要看：第一个口换到
// CLUSTER2 桌面且 HwCursor = 1 时没有启用调用点，叠加窗口只记在翻页记录里。
// 窗口编号 0 是 CLUSTER0 的合法编号，清单里"这一格有没有窗口"一律由 WinOn 的位给出（不看编号），所以 CLUSTER0 当第一
// 个口的第二个叠加窗口时也进得了清单；CLUSTER0 归 VP0 时它是目标 2（DP）的桌面窗口，收集时就不进候选（那条路由
// RkgDispDpDeskClose 收尾），与别的候选一样按归属判。
// Ctrl 是读回的使能寄存器（Esmart 是 REGION0_CTRL，Cluster 是 WIN_CTRL0，WIN_EN 在 bit0）。每个候选按
// RkgDispCalcMpoCloseTable 排关窗的笔（Esmart 3 笔、Cluster 3 笔，都是只改那几位的读改写），本口有笔时再加一笔本口的
// CFG_DONE。不关的候选：WinOn 的位为 0 的格；前面已经出现过的同一个窗口（两份记录常常记的是同一个）；等于任一口在当前
// 桌面窗口上的那个窗口（DeskOn 的位为 1 的口，记录万一错位，也不能把正在扫桌面的窗口关掉，计进 DeskSkip）；已经关着
// 的。桌面窗口一笔不写，复位之后照旧扫描。
#define RKG_DISP_MPO_RESET_CAND    6u   // 每口候选：池启用记录两格 + 两个源各两层的翻页记录
// 本口关过窗口时，桌面窗口的混合器同时写回不透明（四笔，DeskMixOff 为 0 时不写）：叠加窗口全关之后桌面之下只有背景，
// 预乘 Alpha 会让桌面的 Alpha 透出背景色。
#define RKG_DISP_MPO_RESET_WRITES  (RKG_DISP_PORT_COUNT * (RKG_DISP_MPO_RESET_CAND * 2u + RKG_DISP_MPO_MIX_COUNT + 1u))

typedef struct _RKG_DISP_MPO_RESET_IN {
  uint32_t DeskWin[RKG_DISP_PORT_COUNT];                         // 每口当前的桌面窗口（Disp->Desk.DeskWin），有没有看 DeskOn
  uint32_t DeskOn;                                               // 位 = RKG_DISP_PORT_BIT(口)：DeskWin[口] 有效
  uint32_t DeskMixOff[RKG_DISP_PORT_COUNT];                      // 每口桌面窗口的混合器偏移（池的 Desktop.MixerOff）
  uint32_t Win[RKG_DISP_PORT_COUNT][RKG_DISP_MPO_RESET_CAND];    // 候选（编号可以是 CLUSTER0）；有没有看 WinOn：
                                                                 //  0、1 池记录，2 + 源 × 2 + 层 − 1 翻页
  uint32_t WinOn[RKG_DISP_PORT_COUNT];                           // 位 = 这一格的窗口有效（一位一口）
  uint32_t Ctrl[RKG_DISP_PORT_COUNT][RKG_DISP_MPO_RESET_CAND];   // 读回的使能寄存器（这一格没有窗口时不读、不看）
} RKG_DISP_MPO_RESET_IN, *PRKG_DISP_MPO_RESET_IN;

typedef struct _RKG_DISP_MPO_RESET {
  uint32_t           Count;                                             // 写清单的笔数（含各口的 CFG_DONE）
  RKG_DISP_WIN_WRITE W[RKG_DISP_MPO_RESET_WRITES];                      // 按口、按候选排；Mask 不是整字时读改写
  uint32_t           Closed[RKG_DISP_PORT_COUNT][RKG_DISP_MPO_RESET_CAND];  // 这一格关掉的窗口（编号可以是 CLUSTER0）
  uint32_t           ClosedOn[RKG_DISP_PORT_COUNT];                      // 位 = 这一格关掉了窗口（见 Closed）
  uint32_t           PortMask;                                          // 发了 CFG_DONE 的口（位 = RKG_DISP_PORT_BIT）
  uint32_t           DeskSkip;                                          // 记录等于桌面窗口而没关的格数（诊断用）
} RKG_DISP_MPO_RESET, *PRKG_DISP_MPO_RESET;

// 回笔数；In 或 Out 为空时返回 0（Out 非空时清零）。纯函数，任意 IRQL（蓝屏路径也调）。
uint32_t RkgDispCalcMpoResetWrites(const RKG_DISP_MPO_RESET_IN *In, RKG_DISP_MPO_RESET *Out);

// ---- 一帧提交放行的平面数 ----
// 开关 0 与探测档放行一个平面（探测档另回原因，日志写 "probe mode"）；按池的档放行本口池的平面数。
// 本口池给 0 个平面时仍放行一个：桌面那一层永远要能换帧，能力报 0 个平面不等于拒绝每一次翻页。
#define RKG_DISP_MPO_ALLOW_OK     0u   // 平面数在本口放行的范围内
#define RKG_DISP_MPO_ALLOW_PROBE  1u   // 探测档（Mpo = 2）只放行单平面
#define RKG_DISP_MPO_ALLOW_COUNT  2u   // 超过本口放行的平面数（开关 0，或池只有一个平面）
#define RKG_DISP_MPO_ALLOW_PARAM  3u   // 入参为空

typedef struct _RKG_DISP_MPO_ALLOW_IN {
  uint32_t Planes;      // 系统给的平面数
  uint32_t Mode;        // 开关的档（RkgDispCalcMpoMode 的归一值或开关原值，两者都收）
  uint32_t PoolPlanes;  // 本口池的平面数（0、1、2）；只有按池的档读它
} RKG_DISP_MPO_ALLOW_IN, *PRKG_DISP_MPO_ALLOW_IN;

// 返回 RKG_DISP_MPO_ALLOW_*；Allowed 允许为空（只看结论时不给放行数）。
uint32_t RkgDispCalcMpoPlaneAllow(const RKG_DISP_MPO_ALLOW_IN *In, uint32_t *Allowed);

// 上面结论的固定英文名（日志行用）。不认识的值返回 "unknown"。
const char *RkgDispCalcMpoAllowName(uint32_t Result);

// =====================================================================================================================
// 多平面完成上报
// =====================================================================================================================
// 每源一份记录，分"待生效的一笔"与"已生效的一笔"。参考按整笔提交确认：所有平面写完之后发一笔 CFG_DONE，帧起点中断里
// 读 REG_CFG_DONE，本口位已自清才把这一笔提交的完成事件发出 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:
// 2028-2036、2347-2358]。本驱动照这个做法记账：
//   1. 一次设扫描地址调用把它提到的每一层（开着的与关掉的，含层 0）的 PresentId 记进本源"待生效的一笔"
//      （RkgDispCalcMpoSetPut），并给这一笔打上写组序号；同一帧里来的几次调用合进同一笔（WDK 允许同一个垂直同步里分两次
//      调用各翻一个平面）。
//   2. 帧起点中断判这一笔整笔生效（写组已发布、要出帧的口的 CFG_DONE 位都在它之后自清，判据见 dispout_calc.c 的
//      RkgDispCalcFlipConfirmed）之后，把它整笔合进"已生效的一笔"（RkgDispCalcMpoSetLatch）。
//   3. DPC 按"已生效的一笔"填通知：编号非 0 的每一层一项（RkgDispCalcMpoVsyncPlanes）。各层的编号来自同一笔，系统的
//      翻页项按图层位图逐层比，位图里的层（含这一笔关掉的层与层 0）都在同一张通知里。
// 关掉的叠加层：它的编号与开着的层一样进这一笔，生效后照报；之后另一笔生效、而那一笔没再提这一层时，这一层从
// "已生效的一笔"里去掉，不再报。系统给的编号为 0（系统自己关平面，或普通翻页关掉开着的叠加窗口）时，生效后这一层
// 直接去掉。层 0 关着（只让叠加层显示）时只记编号、没有地址，同一笔生效后照报这个编号；层 0 不会被去掉：它的编号
// 决定报哪种通知（RkgDispCalcVsyncKind）。
// 同一层在一笔生效之前被提了两次时，后一次的编号盖掉前一次，前一次不单独报。WDK 写明同一个垂直同步里可以分两次调用
// 各翻一个不同的平面 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/multiplane-overlay-vidpn-presentation.md:16]；
// 同一平面在下一个垂直同步之前有多个未完成的覆盖翻页，要驱动以 DXGK_DRIVERCAPS.MaxQueuedMultiPlaneOverlayFlipVSync 声明
// [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/hardware-flip-queue.md:17]，本驱动报 0（qai.c），
// 硬件翻页队列 MaxHwQueuedFlips 也报 0。所以系统不应送来这种输入 `[推断: 文档没写报 0 时系统的确切做法]`；出现时
// 写一行（层与前后两个编号，RkgDispCalcMpoSetOverwrite 判），供开发板核对。
// 系统给的 PresentId 从 1 起（开发板实测：三个缓冲轮转的编号为 1、2、3），0 表示没有编号。
typedef struct _RKG_DISP_MPO_SET {
  uint32_t Layers;                          // 待生效的一笔：这一笔提到的层（位 L = 层 L）；已生效的一笔：不用
  uint32_t Closed;                          // 关掉的叠加层（位 L）；层 0 不记
  uint64_t Id[RKG_DISP_MPO_MAX_PLANES];     // 各层的 PresentId，0 = 没有编号
  uint64_t Mst[RKG_DISP_MPO_MAX_PLANES];    // 叠加层开着时窗口 REGION0_YRGB_MST 的 32 位值（诊断与已扫地址）；层 0 与关掉的层为 0
} RKG_DISP_MPO_SET, *PRKG_DISP_MPO_SET;

// 把一层记进待生效的一笔：Id 与 Mst 盖掉这一层已记的值，Closed 非 0 时这一层记成关掉（Mst 记 0）。层号不小于
// RKG_DISP_MPO_MAX_PLANES 或 Set 为空时什么都不做。层 0 不记关掉。
void RkgDispCalcMpoSetPut(RKG_DISP_MPO_SET *Set, uint32_t Layer, uint64_t Id, uint64_t Mst, uint32_t Closed);

// 这一层是不是已在待生效的一笔里、带着另一个非 0 编号（后一次 Id 也非 0）：返回 1 时 *Old 是前一次的编号，这一次会盖掉它。
// 同一次调用对同一层记两遍同一个编号、关层不带编号（Id 为 0）都返回 0。Set 为空或层号越界返回 0。
uint32_t RkgDispCalcMpoSetOverwrite(const RKG_DISP_MPO_SET *Set, uint32_t Layer, uint64_t Id, uint64_t *Old);

// 待生效的一笔整笔生效：上一笔里关掉、这一笔没再提的叠加层先去掉（编号与地址清 0）；再把 Pend->Layers 里的每一层
// 盖进 Scan（编号、地址与关掉标记），关掉而编号为 0 的叠加层同样去掉。Pend 或 Scan 为空时什么都不做。
void RkgDispCalcMpoSetLatch(const RKG_DISP_MPO_SET *Pend, RKG_DISP_MPO_SET *Scan);

// 驱动记录里开着的叠加层（位 0 = 层 1、位 1 = 层 2；平面集合变化的日志行用）：待生效的一笔提了这一层时按它开没开，
// 没提时按已生效的一笔（编号或地址非 0 且没关掉）。参数为空时返回 0。
uint32_t RkgDispCalcMpoSetOpen(const RKG_DISP_MPO_SET *Pend, const RKG_DISP_MPO_SET *Scan);

// ---- 等完成的翻页（DPC 的 500 ms 守护） ----
// 驱动收下一次第 3 版翻页时按（源，层号）记下开着的平面的编号与时刻（AccId、AccT，每次覆盖成最新的一次）；DPC 每次
// 报完成时记下这一层最近一次报出的非 0 编号（DoneId）。AccId 不等于 DoneId、收下已过 RKG_DISP_MPO_WAIT_WARN_MS 时，
// 系统的翻页队列里就有一项在等这个编号，约 2 秒后会按翻页队列超时进入超时恢复，所以先写一行。同一个编号只写一次
// （WarnedId），同一源两行至少隔 RKG_DISP_MPO_WAIT_GAP_MS。时刻都是 100 ns 单位（KeQueryInterruptTimePrecise，与日志
// 行首的时刻同一个钟）。
#define RKG_DISP_MPO_WAIT_WARN_MS  500u
#define RKG_DISP_MPO_WAIT_GAP_MS   1000u

typedef struct _RKG_DISP_MPO_WAIT_IN {
  uint64_t AccId;      // 收下的最新编号（0 = 这一层没收过）
  uint64_t AccT;       // 收下的时刻（0 = 尚未记录）
  uint64_t DoneId;     // 这一层最近一次报出的非 0 编号
  uint64_t WarnedId;   // 已经写过等待行的编号
  uint64_t Now;        // 现在
  uint64_t LastLogT;   // 本源上一行等待行的时刻（0 = 没写过）
} RKG_DISP_MPO_WAIT_IN, *PRKG_DISP_MPO_WAIT_IN;

// 返回 1 = 现在写一行（WaitMs 回已等的毫秒数），0 = 不写（没在等、未到 500 ms、写过了，或离本源上一行不到 1 秒）。
// WaitMs 允许为空。
uint32_t RkgDispCalcMpoWaitLate(const RKG_DISP_MPO_WAIT_IN *In, uint32_t *WaitMs);

// 通知里的一项：层号与已扫编号。
typedef struct _RKG_DISP_MPO_VSYNC_ITEM {
  uint32_t Layer;
  uint64_t PresentId;
} RKG_DISP_MPO_VSYNC_ITEM, *PRKG_DISP_MPO_VSYNC_ITEM;

// 一张通知的输入：适配器报的平面数上限与每层的已扫编号（0 = 这一层没开）。
typedef struct _RKG_DISP_MPO_VSYNC_IN {
  uint32_t CapsOn;                          // 适配器报了多平面叠加（Disp->Plane.MpoCapsOn）
  uint32_t MaxPlanes;                       // 适配器报的 MaxOverlayPlanes
  uint64_t Id[RKG_DISP_MPO_MAX_PLANES];     // 每层的已扫编号，0 = 这一层没开
} RKG_DISP_MPO_VSYNC_IN, *PRKG_DISP_MPO_VSYNC_IN;

// 排一张通知的平面项。回项数：0 表示这次不按平面报（适配器没报多平面叠加、入参为空，或一层也没开），调用方
// 照旧报 CRTC_VSYNC。项数不超过 Max（调用方给的容量）、MaxPlanes 与 RKG_DISP_MPO_MAX_PLANES 里最小的那个。
uint32_t RkgDispCalcMpoVsyncPlanes(const RKG_DISP_MPO_VSYNC_IN *In, RKG_DISP_MPO_VSYNC_ITEM *Out, uint32_t Max);

// 打开一个线性 Cluster 的写清单。返回 RKG_DISP_MPO_CL_*，Out 一定填好（拒绝时笔数为 0）。
// 只算不写：寄存器的写与提交归调用方，与桌面窗口同一笔 CFG_DONE。
uint32_t RkgDispCalcMpoClusterOpenWrites(const RKG_DISP_MPO_CL_IN *In, RKG_DISP_MPO_CL_PLAN *Out);

// 关一个线性 Cluster：两笔读改写——WIN_CTRL0 bit0 与 CLUSTER_CTRL bit0 都清 0，别的位不动。
// 回笔数（成功 2）；窗口不是 CLUSTER0～3、Out 为空或 Max 不足 2 返回 0。
uint32_t RkgDispCalcMpoClusterCloseWrites(uint32_t Window, RKG_DISP_WIN_WRITE *Out, uint32_t Max);

// 打开一个 AFBC Cluster 的 20 笔写清单。返回 RKG_DISP_MPO_CL_*，Out 一定填好
// （拒绝时笔数为 0）。源矩形越出分配、或隔行取时源的顶边不合取行步长时返回 RKG_DISP_MPO_CL_REJ_LAYOUT。
uint32_t RkgDispCalcMpoClusterAfbcWrites(const RKG_DISP_MPO_CL_AFBC_IN *In, RKG_DISP_MPO_CL_AFBC_PLAN *Out);

// 打开前的电源核对：返回 RKG_DISP_MPO_CL_PD_*。只读入参，不读寄存器、不写 SYS_PD_CTRL。
// CLUSTER1～3 先判父域 CLUSTER0 再判本窗口；CLUSTER0 只判自己。
uint32_t RkgDispCalcMpoClusterPower(uint32_t Win, uint32_t SysStatus0);

// 上面两个结果码的固定英文名（日志行用）。不认识的值返回 "unknown"。
const char *RkgDispCalcMpoClName(uint32_t Result);
const char *RkgDispCalcMpoClPowerName(uint32_t Result);

// ---- 层 0（桌面窗口）的写表：核对试算与翻页排表共用 --------------------------------------------------------------------------------
// 层 0 的复合几何（RkgDispCalcMpoLayer0Geom）填进桌面窗口的写表：Esmart 桌面 11 笔（RkgDispCalcLayerWindowWrites，
// 倍率上限 1/8～8 由本函数按同一口径判——桌面写表本身不核倍率）、Cluster 桌面按布局选线性 13 笔
// （RkgDispCalcMpoClusterOpenWrites）或 AFBC 20 笔（RkgDispCalcMpoClusterAfbcWrites：倍率 1/4～4、越出分配、隔行取时
// 源顶边不合取行步长都由写表判）。核对与翻页调的是同一个函数、同一张表，两处对同一个平面的结论相同。转换位不在这里并入
// （翻页经 RkgDispCalcWinTableYuv 并进最后一笔），隔行取为 0（带缩放的层 0 自己缩放）。
// 由层 0 的复合几何填写表的入参，核对试算与翻页排表共用（两处不会各填一套）：
//   Geom   —— Esmart 桌面窗口的 11 笔写表（RkgDispCalcLayerWindowWrites，横向滤波按 L0->StretchQuality 取
//             RkgDispCalcLayerWindowWritesFilter）直接收窗口几何；
//   Cl     —— Cluster 桌面的线性 13 笔（RkgDispCalcMpoClusterOpenWrites）；源矩形的左、上按原样，扫描地址由写表
//             按 Pa + 源上 × 行距 + 源左 × 4 算；
//   Af     —— Cluster 桌面的 AFBC 20 笔（RkgDispCalcMpoClusterAfbcWrites）；源左上同时写进 AFBCD_PIC_OFFSET（解码起点）
//             与 TRANSFORM_OFFSET（块内偏移：左 ÷ 16 的余数、上 ÷ 8 的余数）。
// L0 为空时全部清 0。窗口、格式、读通道号、地址与电源由调用方填。纯函数，任意 IRQL。
void RkgDispCalcMpoLayer0WinIn(const RKG_DISP_MPO_LAYER0_GEOM *L0, uint32_t Format, uint32_t Pitch,
                               RKG_DISP_WIN_GEOM *Geom, RKG_DISP_MPO_CL_IN *Cl, RKG_DISP_MPO_CL_AFBC_IN *Af);

// 层 0（桌面窗口）的写表入参：几何来自 RkgDispCalcMpoLayer0Geom，其余与窗口写表相同。
typedef struct _RKG_DISP_MPO_LAYER0_TABLE_IN {
  uint32_t Window;                     // 本口的桌面窗口（RKG_DISP_WIN_*）
  uint32_t Format;                     // 分配格式，D3DDDIFMT_*
  uint32_t Layout;                     // 分配布局（RKG_DISP_MPO_LAYOUT_*）
  uint32_t BufW;                       // 分配宽高（像素）：源矩形要在分配之内；AFBC 的头表行距与 [15:0] 按分配宽，超块列数按源宽
  uint32_t BufH;
  uint32_t Pitch;                      // 行距（字节；线性表写 VIR）
  uint64_t Pa;                         // 分配首地址（核对试算用占位地址 RKG_DISP_MPO_CHECK_PA）
  uint32_t SysStatus0;                 // SYS_STATUS0 整字现值（核对按开着传 0）
  uint32_t StretchQuality;             // 层 0 的拉伸质量原值（RKG_DISP_MPO_SQ_*）：Esmart 桌面窗口按它选横向放大的滤波
  const RKG_DISP_MPO_LAYER0_GEOM *L0;  // 复合后的几何
} RKG_DISP_MPO_LAYER0_TABLE_IN, *PRKG_DISP_MPO_LAYER0_TABLE_IN;

// 返回 RKG_DISP_MPO_FL_OK 或 RKG_DISP_MPO_FL_WINPLAN；拒绝时 *Field/*Value 是 RKG_DISP_MPO_WF_* 与取值
// （核对换算成自己的字段码，原因串取 RkgDispCalcMpoWinFieldName）。*Kind 返回 0 = Esmart、1 = 线性 Cluster、
// 2 = AFBC Cluster。Plan 按类别与布局读（E/C/A，与叠加平面的写表结果同一张联合）。
uint32_t RkgDispMpoLayer0Table(const RKG_DISP_MPO_LAYER0_TABLE_IN *In, RKG_DISP_MPO_OV_PLAN *Plan,
                               uint32_t *Kind, uint32_t *Field, int32_t *Value);

// ---- 层 0 在一笔翻页里的写法 ------------------------------------------------------------------------------------------------------
// 翻页一侧的判定（判定核心在这里，翻页只搬记录与矩形）：这一层 0 与"上一次写进桌面窗口的层 0 几何"相同就只换
// 扫描地址，不同就写整张表——整幅 1:1 按窗口几何记录，带缩放按复合几何（RkgDispCalcMpoLayer0Geom）。
// Rec 是"上一次写进桌面窗口的层 0 几何"的纯数据副本（翻页从 Disp->Desk.DeskL0[Port] 搬入；字段见 dispout_state.h 的
// RKG_DISP_DESK_L0——本头不包含 dispout.h，两份结构各写一份），SeqOk 非 0 表示记录读完整（序号偶数且两次相同），
// WantSeq 是这一笔的窗口描述提交号（换模式与绑定换过描述之后第一次翻页照现行写整张表），Layout/Format/Pitch 是
// 这一笔的缓冲，Whole = 这一层 0 是整幅 1:1（没有平面矩形时也是），P 是层 0 的矩形（整幅或没有时传 NULL）。
typedef struct _RKG_DISP_MPO_L0_REC {
  int32_t  WantSeq;    // 上一次整张表写成时的窗口描述提交号
  uint32_t Valid;      // 1 = 记录有效
  uint32_t Whole;      // 1 = 上一次写的是按窗口几何记录的整张表（整幅 1:1）
  uint32_t Layout;     // 上一次写表时缓冲的布局
  uint32_t Format;     // 上一次写表时的格式
  uint32_t Pitch;      // 上一次写表时缓冲的行距
  int32_t  SrcLeft;    // 上一次写的层 0 矩形（Whole = 1 时为 0）
  int32_t  SrcTop;
  uint32_t SrcW;
  uint32_t SrcH;
  int32_t  DstLeft;
  int32_t  DstTop;
  uint32_t DstW;
  uint32_t DstH;
} RKG_DISP_MPO_L0_REC, *PRKG_DISP_MPO_L0_REC;

#define RKG_DISP_MPO_L0_ADDR    0u   // 只换扫描地址（快路径）
#define RKG_DISP_MPO_L0_RECORD  1u   // 整张表按窗口几何记录（整幅 1:1，与"回到单层"一支相同）
#define RKG_DISP_MPO_L0_SCALE   2u   // 整张表按层 0 的复合几何（核对与翻页共用 RkgDispCalcMpoLayer0Geom）
uint32_t RkgDispCalcMpoLayer0How(const RKG_DISP_MPO_L0_REC *Rec, uint32_t SeqOk, int32_t WantSeq, uint32_t Layout,
                                 uint32_t Format, uint32_t Pitch, uint32_t Whole, const RKG_DISP_MPO_PLANE_IN *P);

// 写清单的容量按 61 写死（见上面那张 AFBC 表），这里在编译期钉住它与写表、混合器四笔、Cluster 混合级四笔的关系：
// 两个叠加平面都是 AFBC 的 Cluster 时也装得下。
typedef char RkgDispMpoFlipWritesCheck[(RKG_DISP_MPO_FLIP_WRITES ==
    1u + RKG_DISP_MPO_MIX_COUNT +
    2u * (RKG_DISP_MPO_CL_AFBC_WRITES + RKG_DISP_MPO_MIX_COUNT + RKG_DISP_MPO_MIX_COUNT)) ? 1 : -1];

// =====================================================================================================================
// 能力查询与核对两个 DDI 的计数与日志限频
// =====================================================================================================================
// 核对通过时若既不写日志也不计数，开发板上无法看出系统是否调用核对、调用几次、传入什么属性。因此这里定计数的
// 归属与日志的限频；计数本身与日志行在 dispout_mpo.c 的两个 DDI 里。
#define RKG_DISP_MPO_LOG_FIRST  8u     // 每源前 8 次逐次写
#define RKG_DISP_MPO_LOG_EVERY  256u   // 之后每 256 次写一次

// 第 Nth 次（从 1 数）要不要写日志：前 RKG_DISP_MPO_LOG_FIRST 次、之后每 RKG_DISP_MPO_LOG_EVERY 次一次；
// Changed 非 0（这次的结果与该源上一次不同）时也写，免得开机时用掉前 8 次、上板那几次的变化落在两次之间看不到。
// Nth 为 0（没计上数）返回 0。
uint32_t RkgDispCalcMpoLogDue(uint32_t Nth, uint32_t Changed);

// 核对放行的平面配置键（只给日志用，不参与核对的结论）：本源这次放行的平面个数，加每个平面的层号、分到的窗口、
// 格式与颜色空间（ColorSpaceType），按 FNV-1a 折成 32 位。驱动按源记上一次放行的键，键变了就当 RkgDispCalcMpoLogDue
// 的 Changed，在限频之外多写一次放行行：平面数不变、只换了窗口、格式或颜色空间时（例如前一个应用在 CLUSTER0 上叠
// 一个 RGB 平面，下一个应用在 ESMART0 上叠一个 NV12 平面，都是两个平面）也必有一行，不会落在前 8 次与每 256 次之间
// 看不到。键不含源与目标矩形：拖窗口时每次核对的矩形都在变，含了矩形限频就形同虚设。
// 窗口没分到时调用方写 RKG_DISP_MPO_PASS_NO_WIN（窗口编号 0 是 CLUSTER0，不能拿 0 当没有窗口）；读不到分配记录时
// 格式写 0xFFFFFFFF（与放行行同一取值）。回值不为 0，0 留给"本源还没放行过"。Planes 为空时按 0 个平面算。
// 32 位键有碰撞的可能（约四十亿分之一），访问上时只是少写一行日志。
#define RKG_DISP_MPO_PASS_NO_WIN  0xFFFFFFFFu
typedef struct _RKG_DISP_MPO_PASS_PLANE {
  uint32_t Layer;       // 层号（LayerIndex）
  uint32_t Window;      // 分到的窗口（RKG_DISP_WIN_*），没分到写 RKG_DISP_MPO_PASS_NO_WIN
  uint32_t Format;      // 分配记录里的格式（D3DDDIFORMAT 或 FourCC）
  uint32_t ColorSpace;  // 平面属性的 ColorSpaceType
} RKG_DISP_MPO_PASS_PLANE;

uint32_t RkgDispCalcMpoPassKey(const RKG_DISP_MPO_PASS_PLANE *Planes, uint32_t Count);

// 一个平面的 VidPnSourceId 在计数里的位：0 与 1 返回 1 << 源号，越界返回 0（越界的源号没有计数格，由核对拒绝并写原因）。
uint32_t RkgDispCalcMpoSourceBit(uint32_t Source);

// 一次核对调用该加哪几格计数。Mask 是本次调用涉及的源（各平面 RkgDispCalcMpoSourceBit 的或），PlaneCount 是
// 系统给的平面数，Supported 是核对的结论（非 0 = 放行）。一次调用跨源时，涉及的每个源都记一次调用，
// 结论按整次调用记：整次拒绝时两个源都记拒绝。
//   Calls[s]、Pass[s]、Reject[s]：涉及源 s 记 1，Pass 与 Reject 二选一；
//   Empty：平面数为 0（关平面，放行），不涉及任何源；
//   NoSource：平面数非 0 却没有一个合法源（平面表为空、平面全为空或源号全越界），这种调用一定被拒。
// 不变式：每个源 Calls = Pass + Reject；Mask 为 0 时 Empty + NoSource = 1，否则两者都是 0。
typedef struct _RKG_DISP_MPO_TALLY {
  uint32_t Calls[RKG_DISP_MPO_SRC_COUNT];
  uint32_t Pass[RKG_DISP_MPO_SRC_COUNT];
  uint32_t Reject[RKG_DISP_MPO_SRC_COUNT];
  uint32_t Empty;
  uint32_t NoSource;
} RKG_DISP_MPO_TALLY, *PRKG_DISP_MPO_TALLY;

void RkgDispCalcMpoTally(uint32_t Mask, uint32_t PlaneCount, uint32_t Supported, RKG_DISP_MPO_TALLY *Out);

// 整次调用因一个源被拒时，同一次调用里其它源的归属：回 Mask 去掉失败源的那一位。失败源越界时回整份 Mask。
uint32_t RkgDispCalcMpoOtherSources(uint32_t Mask, uint32_t FailingSource);

// 两份能力的六个字段有没有不同（任一字段不同返回 1）。能力查询据此在返回值变化时多写一行。任一指针为空返回 1。
uint32_t RkgDispCalcMpoCapsDiffer(const RKG_DISP_MPO_CAPS *A, const RKG_DISP_MPO_CAPS *B);

// 倍率位型（IEEE 754 单精度）换成千分之一的整数，向下取整，供日志打印：0x41000000 → 8000，0x3F800000 → 1000。
// 0 返回 0；负数、非规格化数、无穷与 NaN 返回 0xFFFFFFFF（能力不会报这些，日志里一眼看得出是坏值）；
// 超过 0xFFFFFFFE 的正数返回 0xFFFFFFFE。内核不用浮点，所以按位算。
uint32_t RkgDispCalcMpoFactorMilli(uint32_t Bits);

// =====================================================================================================================
// 多平面翻页的拒绝行与通过行（两个设扫描地址 DDI）
// =====================================================================================================================
// 每帧翻页在中断同步里进来（DIRQL），GpuLog 在那里丢弃，所以驱动先把要写的一行记进显示上下文里的小环，
// DPC 再写出来。拒绝每源计数，第 Nth 次要不要写由本函数定：前 RKG_DISP_MPO_FLIP_LOG_FIRST 次、之后每
// RKG_DISP_MPO_FLIP_LOG_EVERY 次一次。通过行（这次写或关叠加窗口的翻页）每源另计一份，用同一个函数。
// Nth 为 0（没计上数）返回 0。
#define RKG_DISP_MPO_FLIP_LOG_FIRST  16u
#define RKG_DISP_MPO_FLIP_LOG_EVERY  256u
uint32_t RkgDispCalcMpoFlipLogDue(uint32_t Nth);

// =====================================================================================================================
// 第 3 版翻页的原始参数记录（诊断）与调用的分类
// =====================================================================================================================
// 系统送来的第 3 版翻页按字段原样写一组日志：调用本身的输入输出标志、平面数、后合成与 HDR 元数据指针、时长与目标
// 翻页时刻；各平面的层号、层号之后的 4 字节、PresentId、输入输出标志、上下文 0 的各字段与平面属性。层号之后的
// 4 字节是 SDK 结构里的对齐填充，不保证为 0；系统若按另一种布局填写，这里会出现本应是 PresentId 低位的值，可与
// PresentId 一项对照。用途是核对结构布局与系统给的取值，判断"平面关闭"的调用是哪一种（见下面的分类）。
// 只记有限的几次：显示上下文建好之后的前 RKG_DISP_MPO_RAW_FIRST 次调用，之后没有开着的平面的调用再记
// RKG_DISP_MPO_RAW_OFF 次。
#define RKG_DISP_MPO_RAW_FIRST  6u
#define RKG_DISP_MPO_RAW_OFF    4u

// 一次第 3 版调用的分类。依据：dwm 的每一次呈现都带非 0 的 PresentId（完成按它上报）；系统自己发的关平面（例如
// 销毁一块正在平面配置里的分配之前）没有对应的呈现，PresentId 是 0。
#define RKG_DISP_MPO_RAW_KIND_PRESENT  0u   // 至少一个平面开着
#define RKG_DISP_MPO_RAW_KIND_OFF_ID   1u   // 没有开着的平面，至少一个平面带非 0 的 PresentId：一次呈现把平面关掉
#define RKG_DISP_MPO_RAW_KIND_OFF_SYS  2u   // 没有开着的平面，PresentId 全是 0（含平面数 0）：系统自己关平面

typedef struct _RKG_DISP_MPO_RAW_PLANE {
  uint32_t Enabled;     // InputFlags.Enabled
  uint64_t PresentId;   // DXGK_MULTIPLANE_OVERLAY_PLANE3.PresentId
} RKG_DISP_MPO_RAW_PLANE, *PRKG_DISP_MPO_RAW_PLANE;

// Planes 为空或 Count 为 0 回 OFF_SYS。
uint32_t RkgDispCalcMpoRawKind(const RKG_DISP_MPO_RAW_PLANE *Planes, uint32_t Count);

// 分类的固定英文名（日志行用）。不认识的值返回 "unknown"。
const char *RkgDispCalcMpoRawKindName(uint32_t Kind);

// 这次要不要写原始参数。Nth 是本次是显示上下文建好之后的第几次第 3 版调用（从 1 数）；OffNth 是本次没有开着的
// 平面时、这是第几次这样的调用（有开着的平面时传 0）。前 RKG_DISP_MPO_RAW_FIRST 次都写；之后只在 OffNth 为
// 1～RKG_DISP_MPO_RAW_OFF 时写。Nth 为 0（没计上数）返回 0。
uint32_t RkgDispCalcMpoRawDue(uint32_t Nth, uint32_t OffNth);

// 第 3 版翻页带的合成后参数（pPostComposition）按源记最近一次的取值；与上一次不同时另写一条原始参数行，
// 不受上面的限次影响，每源每次加载最多 RKG_DISP_MPO_FLIP_POST_LINES 条。指针为空按全 0 记（呈现路径上内核
// 不收空矩形，全 0 不会是一项真实的取值）；比较翻转位、两个矩形与旋转，不比 ModeWidth、ModeHeight。
// 原因：限次的原始参数行在驱动加载后的前几次调用就写完，系统进入虚拟模式之后翻页带的取值要靠这一条看到。
#define RKG_DISP_MPO_FLIP_POST_LINES  64u

// Last 是本源上一次的取值，Now 是这一次的；Lines 是本源已经写过的变化行数。返回 1 = 取值变了且未写满。
// 任一入参为空返回 0。
uint32_t RkgDispCalcMpoFlipPostDue(const RKG_DISP_MPO_POSTCOMP_IN *Last, const RKG_DISP_MPO_POSTCOMP_IN *Now,
                                   uint32_t Lines);

// =====================================================================================================================
// 被拒翻转要记成已扫的各层编号
// =====================================================================================================================
// 多平面那两路的翻页项带多平面标志，系统按图层位图逐层比 PresentId，少报一层就有一层等不到完成。一次调用被拒
// 时一笔寄存器都不写，但要把平面表里每一层的编号记成已扫（开着的与关掉的都记）。这里只算"哪一层记哪个编号"，
// 写进 MpoScanId 由调用方做。
typedef struct _RKG_DISP_MPO_REFUSE_LAYER {
  uint32_t Layer;       // 平面表里这一项的层号
  uint64_t PresentId;   // 这一层这一笔的编号（0 = 系统没给）
} RKG_DISP_MPO_REFUSE_LAYER, *PRKG_DISP_MPO_REFUSE_LAYER;

// 把 Layers[0..Count) 换成三层（层 0、层 1、层 2）各自的编号，先从 Id[0..RKG_DISP_MPO_MAX_PLANES) 清零：
// 层号超过 2 的项不算（不占一层）；同一层出现两次时后面的覆盖前面的（层号归位已经排除这种组合，这里只防调用方
// 填错）。Id 为空时什么都不做。
void RkgDispCalcMpoRefuseIds(const RKG_DISP_MPO_REFUSE_LAYER *Layers, uint32_t Count, uint64_t *Id);

// 驱动从一次调用里读得到的一个平面（与 SDK 的平面结构分开：这里只留拒绝记账要用的字段，主机单测照原样输入
// 开发板上那组值）。Layer 是层号，InFlags 是 InputFlags 的原值（bit0 = 开着的），Contexts 是 ContextCount，
// Segment/Addr 是上下文第 0 项的段号与段地址。
typedef struct _RKG_DISP_MPO_REFUSE_PLANE {
  uint32_t Layer;
  uint32_t InFlags;
  uint64_t PresentId;
  uint32_t Contexts;
  uint32_t Segment;
  uint64_t Addr;
} RKG_DISP_MPO_REFUSE_PLANE, *PRKG_DISP_MPO_REFUSE_PLANE;

typedef struct _RKG_DISP_MPO_REFUSE_TABLE {
  uint32_t                    Count;                  // 表里几项（不超过 RKG_DISP_MPO_MAX_PLANES）
  RKG_DISP_MPO_REFUSE_PLANE   P[RKG_DISP_MPO_MAX_PLANES];
} RKG_DISP_MPO_REFUSE_TABLE, *PRKG_DISP_MPO_REFUSE_TABLE;

// 从一张平面表算出拒绝之后要记成已扫的东西：Id[0..2] 是各层的编号（0 = 这一层不在表里或没给编号）；
// 开着的层 0（InFlags bit0）的段号、段地址与编号写进 DeskSegment / DeskAddr / DeskPresentId，没有开着的层 0
// 时这三项为 0（只换叠加层的调用不能动层 0 的记录）。Table 或 Id 为空时 Id 清零、三项置 0。
void RkgDispCalcMpoRefusePlan(const RKG_DISP_MPO_REFUSE_TABLE *Table, uint64_t *Id, uint32_t *DeskSegment,
                              uint64_t *DeskAddr, uint64_t *DeskPresentId);

// 这次调用的平面表读不读得出来：读不出来就没有可记的编号，拒绝之后回不了成功（保留 STATUS_INVALID_PARAMETER）。
// 读不出来有四种：源号越界（没有源记录）、平面表为空而平面数非 0、平面数超过 RKG_DISP_MPO_MAX_PLANES、
// 某个平面指针为空（FirstNull 是第一个为空的下标，没有时为 0xFFFFFFFF）。第 1 版没有平面表，按读得出来算。
uint32_t RkgDispCalcMpoCallReadable(uint32_t Version, uint32_t PlaneCount, uint32_t TableNull, uint32_t FirstNull,
                                    uint32_t Source);

// Cluster 写表拒绝时不满足的那一项：Result 是线性表（Lin 非空）或 AFBC 表（Afbc 非空）回的 RKG_DISP_MPO_CL_REJ_*，
// 按同一张表的入参写出字段名、取值与要求（英文，进写点拒绝行）。Result 为 OK、两份入参都为空或 Why 为空时，
// Why->Field 为 NULL（Why 为空时什么都不写）。
void RkgDispCalcMpoClWhy(uint32_t Result, const RKG_DISP_MPO_CL_IN *Lin, const RKG_DISP_MPO_CL_AFBC_IN *Afbc,
                         RKG_DISP_WRITE_WHY *Why);
