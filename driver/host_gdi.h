// host_gdi.h：宿主窄头——GPU 呈现路线给显示文件（dispout_blt.c、dispout_pblt.c）的两个入口，实现在 hwq.c：
//   RkgGpuGdiRecRegister 登记写好的 'DBLT' 记录（转调 RkgHwqGdiRecRegister），RkgGpuCsParamRegs 取队列的 CS 参数
//   寄存器号（与环序言同源，JsParamsFromCsif）。调用方不再包含 hwq.h、jobseq.h，也不读引擎上下文的 Csif。
//   只包含 rk3588gpu.h，记录类型按标记前置声明（定义在 dispout_scan_k.h）。
// 文档：DSP-PRES-BLT
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include "rk3588gpu.h"

struct _RKG_DISP_BLT_REC;

// 登记一条写好的 'DBLT' 记录（Rec 是调用方栈上刚写好、已核完的那一份；Src 是呈现所在的上下文，只进日志）。GDI 执行端
// 只执行与登记逐字节相同的记录，认领即作废（规则见 hwq.h 的 RkgHwqGdiRecRegister / RkgHwqGdiRecClaim）。PASSIVE。
_IRQL_requires_(PASSIVE_LEVEL) VOID RkgGpuGdiRecRegister(_In_ PGPU_DEVICE Dev, _In_opt_ const VOID *Src,
                                                         _In_ const struct _RKG_DISP_BLT_REC *Rec);

// 队列的 CS 参数寄存器号：三个计数抄引擎上下文的 Csif（cs_reg_count、unpreserved_cs_reg_count、
// scoreboard_slot_count），AddrReg、ValReg 按 JsParamsFromCsif 的规则算（本板 92、94）。
typedef struct _RKG_GPU_CS_PARAM_REGS {
  ULONG CsRegCount;          // Csif.cs_reg_count
  ULONG UnpreservedCount;    // Csif.unpreserved_cs_reg_count
  ULONG ScoreboardCount;     // Csif.scoreboard_slot_count
  ULONG AddrReg;             // MOV48 / CALL 的地址寄存器；返回 FALSE 时为 0
  ULONG ValReg;              // MOV32 / CALL 的值寄存器；返回 FALSE 时为 0
} RKG_GPU_CS_PARAM_REGS;

// 先清零 Out。没有引擎上下文（Dev->Eng 为空）时返回 FALSE，三个计数留 0；否则填三个计数，JsParamsFromCsif 收下这组
// 计数时填 AddrReg、ValReg 并返回 TRUE，拒收时返回 FALSE（三个计数照填，供调用方写拒绝行）。PASSIVE。
_IRQL_requires_(PASSIVE_LEVEL) BOOLEAN RkgGpuCsParamRegs(_In_ PGPU_DEVICE Dev, _Out_ RKG_GPU_CS_PARAM_REGS *Out);
