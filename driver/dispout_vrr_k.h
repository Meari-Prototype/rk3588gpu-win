// dispout_vrr_k.h：可变刷新率的帧长引擎（dispout_vrr.c）在内核一侧的原型与清空点的原因码。
// 文档：DSP-SCAN-VRR
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 与 dispout_vrr.h 分开：那一份是纯函数头，主机单测在用户态编译它，不能出现 BOOLEAN、VOID 与内核类型。
// 本头由 dispout.h 包含（那里已经有 WDK 类型与 RKG_DISP），不要在别的头里单独包含它。
#pragma once

// 每口的状态是 dispout.h 的 RKG_DISP_VRR_PORT，本头只写原型。所有入口的 Target 都是目标号：0 = 第一个 HDMI 口
// （VP2）、1 = 第二个 HDMI 口（VP1）、2 = DP 目标（VP0）；寄存器一律经 RKG_DISP_VRR_TARGET_VP 取 VP 号。

// 清空点的原因（日志里写各自的名字）。
#define RKG_DISP_VRR_RESET_TDR       0u   // 超时恢复（两处）：显示时序不随 GPU 复位，下一次帧开始写回 Vnom
#define RKG_DISP_VRR_RESET_HANDBACK  1u   // 停机交回
#define RKG_DISP_VRR_RESET_DESTROY   2u   // 停设备
#define RKG_DISP_VRR_RESET_COUNT     3u

// 读本口正在扫的那一行（dsp_vcnt）。任意 IRQL，只读寄存器，不拿锁、不分配、不写日志。照瑞芯微内核的
// vop2_read_vcnt 连读两次、两次的差按 13 位回绕不大于 1 才认，最多 10 次；10 次都不成立时取最后一次并计入
// "vcnt retries"。返回 1 = 连读成立，0 = 取了最后一次。Line 为空时不写。DP 目标读 VP0 的计数。
uint32_t RkgDispVrrReadLine(_Inout_ struct _RKG_DISP *Disp, _In_ uint32_t Target, _Out_opt_ uint32_t *Line);

// 扫描期间唯一写 DSP_VTOTAL_VS_END 的一笔（写的是 Target 的 VP）。调用方必须在中断同步里调（帧开始中断，或与
// ISR 串行的翻页路径），写值带立即生效位。判定见 RkgVrrCalcWrite；不写时按原因计数（"过期"与其它各一份）。
// 返回 TRUE = 写了。
BOOLEAN RkgDispVrrWriteVtotal(_Inout_ struct _RKG_DISP *Disp, _In_ uint32_t Target, _In_ uint32_t Vtotal);

// 一笔翻页写完扫描地址与 CFG_DONE 之后调用（同一次调用里，紧跟那几笔写）：按本口现在能不能拉长、这一笔的平面有没有
// 带"不撕裂立即翻页"、以及本笔的呈现时长决定模式与这一帧的总行数，见 RkgVrrCalcFlip。可拉长的口里带不撕裂位时
// 立刻写出这一帧的总行数（读当前行在写之前，与翻页的写同一段中断同步）；不带而时长也为 0 时只记状态，帧开始写回
// 名义值。不能拉长的口（两个 HDMI 口在本驱动里都是）一笔寄存器都不访问。入口可任意 IRQL：状态与写经
// RkgDispMpoRecSync 进中断同步，不分配、不写日志（模式变化由 DPC 写一行）。
VOID RkgDispVrrOnFlip(_Inout_ struct _RKG_DISP *Disp, _In_ uint32_t Target, _In_ BOOLEAN NoTear, _In_ uint32_t Duration);

// 帧开始（场）中断里调用，确认过这一帧的写组之后：先写"帧开始要写"的那一笔（退出的名义值与进入的最长帧都记为这一
// 笔，取走之前清"过期"位，写成功才取走），再按可变模式每帧写最长帧；两者只写一笔。DIRQL：只读状态、写寄存器与
// 计数，不拿锁、不分配、不写日志。
VOID RkgDispVrrOnFrameStart(_Inout_ struct _RKG_DISP *Disp, _In_ uint32_t Target);

// 模式变化行：入口与中断只改模式，由 DPC 在这里写出（disp.vrr 的 mode 行）。PASSIVE/DISPATCH，不拿锁。
VOID RkgDispVrrLogDrain(_Inout_ struct _RKG_DISP *Disp);

// 记下本口的名义时序（PASSIVE，不持 Disp->Lock：它自己取锁读目标的能力）：时序写组提交之后由提交模式的路径
// 调。经中断同步发布，清"过期"位，模式置 NOMINAL，并按本目标的链路能力算 VtotalMax（不 Capable、或名义模式高于
// 链路范围时等于 Vnom；时序不可用时置"过期"位并写一次原因）。
VOID RkgDispVrrNoteTiming(_Inout_ struct _RKG_DISP *Disp, _In_ uint32_t Target, _In_ uint32_t PclkKhz, _In_ uint32_t Htotal,
                          _In_ uint32_t Vnom, _In_ uint32_t VsEnd, _In_ uint32_t VactSt, _In_ uint32_t VactEnd);

// 按一条模式记名义时序（PASSIVE，不持锁）：时序字由 RkgDispCalcVpTiming 按目标算（DP 目标走 RkgDispCalcDpVpTiming
// 的同一组式子）。算不出时序时置"过期"位（一笔不写）。
VOID RkgDispVrrNoteTimingTarget(_Inout_ struct _RKG_DISP *Disp, _In_ uint32_t Target, _In_ const RKG_DISP_EDID_MODE *Mode);

// 按本口现在生效的那一条记名义时序（PASSIVE，不持锁）：第一个口没动过 PHY0 时按接管时读回的固件时序，其余按
// Port0Applied / Port1Applied / DpApplied。没有生效的模式（DP 没有出图、口关着）时置"过期"位并写一次原因，
// 一条寄存器都不写。换模式成功、沿用固件时序、时序不变的提交、恢复接管之后都调它。
VOID RkgDispVrrNoteAppliedTarget(_Inout_ struct _RKG_DISP *Disp, _In_ uint32_t Target);

// 置本口的"过期"位：时序写组即将改写本口的时序，从组开始到调用方记下新的名义时序之间引擎不写 VTOTAL_VS_END。
// 由时序写组的那一侧在组开始之前调（dispout_vop2.c 的 RkgDispVpLightUp、RkgDispDpLightUp，dispout_resume.c 的
// 模拟写回）。字段写经中断同步发布（RkgDispMpoRecSync），任意 IRQL，不分配、不写日志。
VOID RkgDispVrrStale(_Inout_ struct _RKG_DISP *Disp, _In_ uint32_t Target);

// 退出可变模式与固定模式，而这一次没有重写整组时序：清成 NOMINAL、置"过期"位、记下"下一次帧开始写 Vnom"、
// 当前值记成未知（见 RkgVrrCalcExit）。提交 VidPn 的"时序没变"分支与不带不撕裂位的翻页调它；可重复调。
// 寄存器里可能还是拉长的值，由帧开始路径取走"帧开始要写"的那一笔写回名义值（取这一笔之前清"过期"位）。
// 字段写经中断同步发布；任意 IRQL，不分配、不写日志。
VOID RkgDispVrrExit(_Inout_ struct _RKG_DISP *Disp, _In_ uint32_t Target);

// 提交 VidPn 的"时序没变"分支调它（PASSIVE，不持 Disp->Lock）：本口已有名义时序时等同 RkgDispVrrExit；本次设备
// 启动里还没有记过名义时序时等同 RkgDispVrrNoteAppliedTarget（第一次提交就落在时序相同的分支，例如第一个口沿用
// 固件时序、只重写图层）。判据见 RkgVrrCalcSameTiming。
VOID RkgDispVrrCommitSameTiming(_Inout_ struct _RKG_DISP *Disp, _In_ uint32_t Target);

// 清空点：Target 为 RKG_DISP_VRR_TARGETS 时清全部口。模式一律清成 NOMINAL；"过期"位与"帧开始要写"的值按
// KeepTiming 定：
//   KeepTiming = FALSE：置"过期"位（时序已不归本驱动管，例如停机交回、停设备）。
//   KeepTiming = TRUE：保留时序，只记下下一次帧开始写回 Vnom（超时恢复；显示时序不随 GPU 复位）。
// 字段写经中断同步发布；日志在放锁之后由 PASSIVE 一侧写，每处（Target，Reason）第一次一行。
VOID RkgDispVrrReset(_Inout_ struct _RKG_DISP *Disp, _In_ uint32_t Target, _In_ BOOLEAN KeepTiming, _In_ uint32_t Reason);

// 停设备时每口一行计数：notear、wrote nominal、wrote line+guard、no write、fixed、vcnt retries、stale skips。
VOID RkgDispVrrCountsLog(_Inout_ struct _RKG_DISP *Disp);

// 回答一个源想要的一帧时长（100 ns）的两个最接近可达时长。PASSIVE：读发布过的名义时序与目标的链路能力
// （自己取 Disp->Lock 拷一份 VrrCaps），不写硬件、不改引擎状态。
// 本源的每个目标都支持可变刷新率、复制时各目标的时序相同时才有答案：D 为 0 时两个回答都是 0（名义帧长），
// DURATION_MAX 按 0 处理并把原因写成 duration max，其余按 RkgVrrCalcDuration 的集合回答。
// 返回 1 = 有答案（回答可能是 0/0，表示按名义帧长），0 = 不支持，Reason 写原因码（RKG_PDUR_REASON_*）。
// 三个输出指针为空时不写那一项。
uint32_t RkgDispVrrQueryDuration(_In_ struct _RKG_DISP *Disp, _In_ uint32_t Source, _In_ uint32_t Duration,
                                 _Out_opt_ uint32_t *Smaller, _Out_opt_ uint32_t *Larger, _Out_opt_ uint32_t *Reason);

// 建上下文时初始化三个口：模式 NOMINAL、"过期"位 1（还没有名义时序）。
VOID RkgDispVrrInit(_Inout_ struct _RKG_DISP *Disp);
