// rk_res_desc.h：GPU0 _CRS 内存资源的描述符 RKG_DISP_RES 与显示窗口的块序号 RKG_DISP_RES_WIN_*。device.c 把翻译后
//   资源表里的每个描述符按原样交给各窗口的识别：显示（dispout_regs.h 的 RkgDispCalcWinFromRes、
//   RkgDispCalcDpWinFromRes）、视频（video_calc.h 的 RkgVidCalcWinFromRes 与各单元的识别）与 vop_mmu（vopmmu.h 的
//   RkgVopMmuCalcWinFromRes）共用同一份描述符数组。本头只有常量与结构、只依赖定宽整数：dispout_regs.h、vopmmu.h
//   与 video_calc.h 包含它，视频与 vop_mmu 不必为这几项借整个显示寄存器头。
// 文档：INS-ACPI-MDISP、INS-ACPI-MVID
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include <stddef.h>

// ---- 定宽整数：与 rk3588gpu_wddm.h 同款（用户态用 <stdint.h>；内核态 km/crt 里没有 stdint.h，用编译器内建类型） --------
// 本头不包含 rk3588gpu.h、ntddk.h、d3dkmddi.h：主机自测与内核都能直接包含。
#if defined(_KERNEL_MODE)
#  if !defined(_STDINT) && !defined(RKGPU_HAVE_STDINT_TYPES)
#    define RKGPU_HAVE_STDINT_TYPES 1
typedef signed char        int8_t;
typedef unsigned char      uint8_t;
typedef short              int16_t;
typedef unsigned short     uint16_t;
typedef int                int32_t;
typedef unsigned int       uint32_t;
typedef __int64            int64_t;
typedef unsigned __int64   uint64_t;
#  endif
#else
#  include <stdint.h>
#endif

// ---- _CRS 的内存资源：显示窗口的块序号与描述符 ---------------------------------------------------------------
// 新表的 GPU0 _CRS 在 GPU 寄存器窗口（0xFB000000）之后依次给六块显示窗口：VOP2、HDMI0、HDMI1、PHY0、PHY1，
// 最后一块是 VOP2 Gamma 查找表。判定的规则见 dispout_regs.h 的"_CRS 的内存资源 → 显示窗口"一节。
#define RKG_DISP_RES_WIN_VOP2                 0u               // 顺序即 _CRS 里内存资源的顺序
#define RKG_DISP_RES_WIN_HDMI0                1u
#define RKG_DISP_RES_WIN_HDMI1                2u
#define RKG_DISP_RES_WIN_PHY0                 3u
#define RKG_DISP_RES_WIN_PHY1                 4u
#define RKG_DISP_RES_WIN_COUNT                5u               // 五块显示控制器窗口
#define RKG_DISP_RES_WIN_GAMMA                5u               // 第 6 块显示窗 = 第 7 块内存
#define RKG_DISP_RES_WIN_TOTAL                6u               // 含 Gamma 的显示窗口总数
#define RKG_DISP_RES_MEMORY               3u               // CmResourceTypeMemory [SDK: wdm.h（CM_RESOURCE_TYPE）]

typedef struct _RKG_DISP_RES {
  uint32_t Type;          // CM_RESOURCE_TYPE；只认 3 = 内存
  uint64_t Pa;            // Type = 3 时是该资源的基址
  uint32_t Len;           // Type = 3 时是该资源的长度
} RKG_DISP_RES, *PRKG_DISP_RES;
