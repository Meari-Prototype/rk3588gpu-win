// hosttest_mpo.h：主机自测 hosttest_mpo 各源文件共用的声明。
//   test/hosttest_mpo.c 是主文件：检查骨架（Check、Section 与分节小计）、影子寄存器夹具与 main，main 按固定顺序
//   调用各节入口，输出的节序与逐条 ok/FAIL 由它决定。各节的用例按主题分在 test/disp/mpo_*.c，每份单独编译，只改
//   一份时 test/run-disp.ps1 只重编这一份再链接。
//   本头文件只放跨源文件用到的东西：驱动头的包含、开发板的层序与归属读数宏、影子寄存器的大小与两组数组、共用
//   辅助函数的声明（定义在注明的源文件里）、各节入口的原型。只在一个源文件里用到的保持 static，留在那个文件里。
// 文档：DSP-MPO
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#ifndef HOSTTEST_MPO_H
#define HOSTTEST_MPO_H

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define RKG_DISP_CALC_PROTOTYPES     // 展开 dispout_calc.h 的原型段（dispout_calc.c 的原型只有那一份）
#include "dispout_regs.h"   // 窗口编号、端口号与槽区间的常量
#include "dispout_mpo.h"    // 池规划的入参、输出与原因码（纯头，不含内核头）
#include "dispout_calc.h"   // dispout_calc.c 的常量、结构与函数原型
#include "rk3588gpu_uapi.h" // 适配器私有信息的 hw.flags 六位（M40 按 qai.c 的应答重算回答行）

// 两组层序与归属的开发板读数：
//   状态 A（Windows）：OVL_LAYER_SEL = 0x76543210、OVL_PORT_SEL = 0xa5a47738
//   状态 B（Armbian 会话）：OVL_LAYER_SEL = 0x75643120、OVL_PORT_SEL = 0xE4E47531
// 状态 A 下第二个口（VP1）占槽 0～3：CLUSTER0 在槽 0（归 VP0）、CLUSTER1 在槽 1、桌面 ESMART0 在槽 2、光标 ESMART1 在槽 3；
// 第一个口（VP2）占槽 4～7：CLUSTER2 在槽 4、CLUSTER3 在槽 5、桌面 ESMART2 在槽 6、光标 ESMART3 在槽 7。混合器按槽表算，
// 起始号分别是 0 与 4。层 0（桌面）在最上，叠加窗口按层号自上而下排在桌面之下；两张换桌面的布局的层序由换窗与绑定写定：
//   第一个口 CLUSTER2 桌面：槽 4 与槽 6 对调，OVL_LAYER_SEL = 0x74563210；
//   第二个口 CLUSTER1 桌面：槽 1 与槽 2 对调，OVL_LAYER_SEL = 0x76543120。
#define MPO_LS_A       0x76543210u
#define MPO_PS_A       0xa5a47738u
#define MPO_LS_P0_CL2  0x74563210u
#define MPO_LS_P1_CL1  0x76543120u
// CLUSTER0 归第二个口（目标 2 不在已提交拓扑）时的归属与两笔层序。由开发板实测的状态 A 的归属值按设计算出：只把
// OVL_PORT_SEL 的 cluster0_sel_port 字段（[17:16]）是 1（VP1），其余位与状态 A 相同；层序按第二个口的四格布局排定
// （`0x74563102` 与 `0x74563210` 的高 16 位是第一个口 CLUSTER2 桌面的格 `0x7456`，低 16 位是第二个口的格）。
#define MPO_PS_P1_CL0    0xa5a57738u   // CLUSTER0 归 VP1：VP0 没有槽（mux 8）、VP1 槽 0～3
#define MPO_PS_SPLIT     0xa5a47730u   // CLUSTER0 归 VP0、目标 2 在拓扑（VP0 槽 0、VP1 槽 1～3）
#define MPO_LS_P1_4SL    0x74563102u   // 第二个口 CLUSTER1 桌面：槽 0 ESMART0、槽 1 CLUSTER0、槽 2 CLUSTER1、槽 3 ESMART1
#define MPO_LS_P1_4SL_E0 0x74563210u   // 第二个口 ESMART0 桌面：槽 0 CLUSTER0、槽 1 CLUSTER1、槽 2 ESMART0、槽 3 ESMART1
                                       // （与 MPO_LS_P0_CL2 数值相同：两个口各占四格时那两笔说的是同一个值）
#define MPO_LS_P1_3SL    0x74563120u   // 目标 2 在拓扑（第二个口三格）：槽 0 CLUSTER0、槽 1 ESMART0、槽 2 CLUSTER1

// 影子寄存器的模型：读回的是已生效的值，写进去的是待生效的值。待生效的整组在两种时机生效：VP 出帧时取走
//（帧同步），或 OVL_CTRL 的 bit28（REGDONE_IMD）置起时写完立即取走。VOP2 的窗口寄存器就是这样：开发板实测，
// 第二个口写 MST 之后轮询 3 次（24 ms）读回才等于新地址 0xd6a10000。
// 偏移按 4 字节一格放进数组，覆盖 VOP2 块内 0x0000～0x1FFF（三个 Cluster 窗口块都在里面）。
#define SHADOW_REGS 0x800u

// 定义在 test/hosttest_mpo.c
extern uint32_t gShadowLive[SHADOW_REGS];
extern uint32_t gShadowPend[SHADOW_REGS];

// ---- 共用的辅助函数（按定义所在的源文件分组） -----------------------------------------------------------------------
// test/hosttest_mpo.c
void Check (int Ok, const char *Fmt, ...);
void Section (const char *Name);
void ShadowReset (void);
void ShadowSet (uint32_t Off, uint32_t Val);
uint32_t ShadowRead (uint32_t Off);
void ShadowApply (const RKG_DISP_WIN_WRITE *W, uint32_t N, int Cached, uint32_t *Wrote);
void ShadowCommit (void);
void ShadowFrame (void);
uint32_t ShadowAfbcMismatch (const RKG_DISP_MPO_CL_AFBC_PLAN *Plan, uint32_t *First);
// test/disp/mpo_check.c
void PlaneDefault (RKG_DISP_MPO_PLANE_IN *P, uint32_t Layer, uint32_t Win);
void CheckReject (const RKG_DISP_MPO_CHECK3 *Out, uint32_t Plane, uint32_t Field, uint32_t Value, const char *What);
void CheckRejectWhy (const RKG_DISP_MPO_CHECK3 *Out, uint32_t Plane, uint32_t Field, uint32_t Value, const char *Why,
                     const char *What);
void M32LayerOn (RKG_DISP_MPO_ASSIGN_IN *In, uint32_t Layer, uint32_t State, uint32_t Need, uint32_t WasWin,
                 uint32_t WasOn);
// test/disp/mpo_win.c
void WinBase (RKG_DISP_MPO_WIN_IN *In);
// test/disp/mpo_flip.c
void FlipBase (RKG_DISP_MPO_POOL_IN *PoolIn, RKG_DISP_MPO_FLIP_IN *In, uint32_t Port, uint32_t HwCursor,
               uint64_t DeskPa);
// test/disp/mpo_cluster.c
void ClBase (RKG_DISP_MPO_CL_IN *In, uint32_t Win);

// ---- 各节入口（hosttest_mpo.c 的 main 调用；按所在源文件分组，组内按 main 的调用顺序） ------------------------------
// test/disp/mpo_pool.c
void TestMpoPool (void);
void TestMpoOrder (void);
void TestMpoSlotSplit (void);
void TestMpoSlotSplitApply (void);
void TestMpoCaps (void);
void TestMpoDefaults (void);
void TestMpoPoolRegs (void);
// test/disp/mpo_check.c
void TestMpoCheck (void);
void TestMpoSourcePort (void);
void TestMpoPostCompSwitch (void);
void TestMpoPostCompFold (void);
void TestMpoAssign (void);
void TestMpoLayerWindow (void);
// test/disp/mpo_win.c
void TestMpoWin (void);
void TestMpoEnable (void);
void TestMpoPathMap (void);
void TestMpoYuvFormat (void);
void TestMpoYuvCsc (void);
void TestMpoYuvWin (void);
void TestMpoYuvCheck (void);
void TestMpoYuvFlip (void);
void TestMpoSclFilter (void);
void TestMpoSclFlipChain (void);
void TestMpoFlipQuality (void);
// test/disp/mpo_flip.c
void TestMpoFlip (void);
void TestMpoClose (void);
void TestMpoVsync (void);
void TestMpoDdiCount (void);
void TestMpoLayers (void);
void TestMpoCommit (void);
void TestMpoWait (void);
void TestMpoCloseId (void);
void TestMpoRefuse (void);
void TestMpoDeskOff (void);
void TestMpoDeskOnly (void);
void TestMpoReset (void);
void TestMpoRawKind (void);
void TestMpoAllOff (void);
void TestMpoYuvBoard (void);
// test/disp/mpo_cluster.c
void TestMpoCluster (void);
void TestMpoClusterAfbc (void);
void TestMpoFlipAfbc (void);
void TestMpoDeskLayer (void);
void TestMpoCl0 (void);
void TestDpHdrDesk (void);

#endif  // HOSTTEST_MPO_H
