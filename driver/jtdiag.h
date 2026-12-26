// jtdiag.h：系统 TDR 到达时的逐队列进展快照（一次性探针，定因后删）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：KMD-RCV-DIAG、KMD-RCV-DET
//
// 为什么要有它：重活挂住时，系统 5 s TDR 比驱动的 5 s 作业超时早到 20～56 ms（上板读数），submit.c 的
// RkgSchedTimeoutDiagLocked 一次都没来得及写，卡在哪一条命令流、卡在哪一片在驱动侧没有记录。
// 这里在系统 TDR 的入口（engreset.c 的 RkgEngineResetRun，ResetEngine 与 ResetHwEngine 共用；受害组被终止之前）
// 把每条在飞队列的簿记抄一遍：距上次进展多久、在槽时间怎么构成、在途 seqno 的范围与首笔作业在环里的区间、环的取出与
// 写入点、CS 的阻塞原因。
//
// "哪一片"怎么读：CS 号 + 首笔在途 seqno。深递归的派发按片提交（上板读数：一条队列交了 226 笔、完成 164 笔
// 后不再前进），首笔在途 seqno 就是卡住的那一片，笔数差就是它后面还有几片没跑。
// 光线号、SBT 记录这一类只在用户态，驱动侧看不到，这里不造：驱动侧只有环的字节位置、seqno 与 CS 状态。
//
// 只读簿记与接口页：不发固件请求、不写任何字段、不动默认路径（没有开关，日志只在复位入口写一次）。
// 每次开机最多写 RKG_JTDIAG_FULL_ROUNDS 轮全表，之后每 64 轮只写一行计数；每轮最多 RKG_JTDIAG_QUEUE_ROWS
// 条队列行，超出的只计数。单行留在 log.c 的 512 字节上限之内。
#pragma once

#include "render.h"

#define RKG_JTDIAG_FULL_ROUNDS  4u    // 每次开机写全表的轮数（之后只计数）：一次上板最多几次 TDR
#define RKG_JTDIAG_QUEUE_ROWS   24u   // 每轮写出的队列行上限（一个引擎 8 个槽 × 6 条队列也装得下）

// 调用方持 SchedLock（engreset.c 的复位核心本来就持着），本函数不取锁、不等待；PASSIVE。
_IRQL_requires_(PASSIVE_LEVEL)
VOID RkgJtDiagDumpLocked(_In_ PRKG_ENGINE Eng, _In_z_ PCSTR Why);
