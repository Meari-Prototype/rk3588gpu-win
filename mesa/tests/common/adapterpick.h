/*
 * gpu-win/mesa/tests/common/adapterpick.h：图形探针选适配器的公共规则（纯函数）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 用途：开发板上有两个说明、厂商号与设备号都一样的适配器——GPU 内核驱动的一个
 * （LUID 0x00000000:0x009a8a9d）与间接显示驱动（虚拟显示器）的一个
 * （LUID 0x00000000:0x00018537）。只按名字挑会挑到虚拟显示器那个。规则改为先看
 * 适配器类型：间接显示设备与不支持渲染的适配器排除；名字含 RK3588 且厂商号是
 * 0x50434b52 的适配器是候选，多个时取序号最小的。
 *
 * 本文件只吃普通数据（说明、厂商号、LUID 高低 32 位、适配器类型位、类型查询是否
 * 成功及其状态码），输出选中序号与每个适配器的理由；不调任何系统接口，也不包含
 * <d3dkmthk.h>。这样电脑单测不必依赖 SDK 头与显卡驱动。四个探针各自枚举适配器、
 * 查适配器类型，再把结果喂给 adpick_select。
 *
 * 另有两个函数供"显示器属于哪个适配器"的判断使用：adpick_selected_luid 从选法
 * 结果取出选中的 LUID，adpick_judge_own 把显示器所属适配器的 LUID 与它比较。缺省
 * 路径与显式指定 LUID 走同一个比较，理由由调用方按比较结果写出。
 *
 * 类型位的来源：Windows SDK 10.0.26100.0 的 shared/d3dkmthk.h，D3DKMT_ADAPTERTYPE 结构。
 * 位域的位序随 DXGKDDI_INTERFACE_VERSION 变，缺省是 WDDM3_2（见 shared/d3dukmdt.h），
 * 此时 RenderSupported 是 bit0、IndirectDisplayDevice 是 bit6。下面的常量按这个位序写死。
 */
#ifndef GPUWIN_ADAPTERPICK_H
#define GPUWIN_ADAPTERPICK_H

#include <ctype.h>
#include <stdint.h>
#include <string.h>

/* 探针一次最多看多少个适配器（与各探针自己的枚举上限相同） */
#define ADPICK_MAX_ADAPTERS 16

/* D3DKMT_ADAPTERTYPE 的位（见文件头） */
#define ADPICK_BIT_RENDER_SUPPORTED   0x0001u /* bit0  RenderSupported */
#define ADPICK_BIT_DISPLAY_SUPPORTED  0x0002u /* bit1  DisplaySupported */
#define ADPICK_BIT_SOFTWARE_DEVICE    0x0004u /* bit2  SoftwareDevice */
#define ADPICK_BIT_POST_DEVICE        0x0008u /* bit3  PostDevice */
#define ADPICK_BIT_HYBRID_DISCRETE    0x0010u /* bit4  HybridDiscrete */
#define ADPICK_BIT_HYBRID_INTEGRATED  0x0020u /* bit5  HybridIntegrated */
#define ADPICK_BIT_INDIRECT_DISPLAY   0x0040u /* bit6  IndirectDisplayDevice */
#define ADPICK_BIT_PARAVIRTUALIZED    0x0080u /* bit7  Paravirtualized */
#define ADPICK_BIT_ACG_SUPPORTED      0x0100u /* bit8  ACGSupported */
#define ADPICK_BIT_SET_TIMINGS        0x0200u /* bit9  SupportSetTimingsFromVidPn */
#define ADPICK_BIT_DETACHABLE         0x0400u /* bit10 Detachable */
#define ADPICK_BIT_COMPUTE_ONLY       0x0800u /* bit11 ComputeOnly */
#define ADPICK_BIT_PROTOTYPE          0x1000u /* bit12 Prototype */
#define ADPICK_BIT_RUNTIME_PM         0x2000u /* bit13 RuntimePowerManagement */

/* 本驱动适配器的判据：说明里含这个子串，厂商号是这个值（板上实测） */
#define ADPICK_RK3588_NAME      "RK3588"
#define ADPICK_RK3588_VENDOR_ID 0x50434b52u

/* 一个适配器的选法所需信息 */
typedef struct {
   const char *desc;            /* 适配器说明（DXGI 的 Description） */
   uint32_t vendor_id;          /* 厂商号 */
   uint32_t luid_high;          /* LUID 的高 32 位 */
   uint32_t luid_low;           /* LUID 的低 32 位 */
   uint32_t type_bits;          /* D3DKMT_ADAPTERTYPE 的位 */
   int type_query_ok;           /* 类型查询是否成功 */
   uint32_t type_query_status;  /* 失败时的状态码 */
} adpick_adapter;

/* 每个适配器的理由 */
typedef enum {
   ADPICK_R_SELECTED = 0,     /* 选中 */
   ADPICK_R_CANDIDATE,        /* 也符合条件，但序号更大 */
   ADPICK_R_INDIRECT_DISPLAY, /* 间接显示设备 */
   ADPICK_R_NO_RENDER,        /* 不支持渲染 */
   ADPICK_R_NO_NAME,          /* 说明里没有 RK3588 */
   ADPICK_R_NO_VENDOR         /* 厂商号不是 0x50434b52 */
} adpick_reason;

/* 选法结果 */
typedef struct {
   int chosen;                            /* 选中的序号；没有候选时是 -1 */
   int candidate_count;                   /* 符合名字与厂商号条件的适配器个数 */
   adpick_reason reason[ADPICK_MAX_ADAPTERS];
   int repeat[ADPICK_MAX_ADAPTERS];        /* 同一理由的出现次序；首次是 1 */
   int first_of_reason[ADPICK_MAX_ADAPTERS]; /* 同一理由第一次出现的序号 */
} adpick_result;

/* 一个 LUID。have=0 表示未知：没有选中的适配器，或者显示器所属适配器的 LUID
 * 没有查到。比较只看 high 与 low 两个 32 位字段。 */
typedef struct {
   uint32_t high;
   uint32_t low;
   int have;
} adpick_luid;

/* 显示器是否属于选中的适配器 */
typedef enum {
   ADPICK_OWN_SAME = 0,        /* 显示器所属适配器的 LUID 就是选中的 LUID */
   ADPICK_OWN_OTHER,           /* LUID 不同 */
   ADPICK_OWN_NO_MONITOR_LUID, /* 显示器所属适配器的 LUID 没有查到 */
   ADPICK_OWN_NO_SELECTION     /* 没有选中的适配器 */
} adpick_own;

/* 不区分大小写的子串判断（说明里挑 RK3588） */
static inline int
adpick_contains(const char *hay, const char *needle)
{
   size_t nl = strlen(needle);
   if (nl == 0) {
      return 1;
   }
   for (; *hay; ++hay) {
      size_t i = 0;
      while (i < nl && hay[i] && tolower((unsigned char)hay[i]) == tolower((unsigned char)needle[i])) {
         ++i;
      }
      if (i == nl) {
         return 1;
      }
   }
   return 0;
}

/*
 * 按公共规则选适配器。类型查询失败时不排除该适配器（只由调用方打一行原因），再按
 * 名字与厂商号规则挑；符合规则的多个时取序号最小的，其余记为候选。
 */
static inline void
adpick_select(const adpick_adapter *list, int count, adpick_result *out)
{
   int i, j;
   const int n = (count < ADPICK_MAX_ADAPTERS) ? count : ADPICK_MAX_ADAPTERS;

   out->chosen = -1;
   out->candidate_count = 0;
   for (i = 0; i < n; ++i) {
      const adpick_adapter *a = &list[i];
      if (a->type_query_ok) {
         if (a->type_bits & ADPICK_BIT_INDIRECT_DISPLAY) {
            out->reason[i] = ADPICK_R_INDIRECT_DISPLAY;
            continue;
         }
         if ((a->type_bits & ADPICK_BIT_RENDER_SUPPORTED) == 0) {
            out->reason[i] = ADPICK_R_NO_RENDER;
            continue;
         }
      }
      if (!adpick_contains(a->desc, ADPICK_RK3588_NAME)) {
         out->reason[i] = ADPICK_R_NO_NAME;
         continue;
      }
      if (a->vendor_id != ADPICK_RK3588_VENDOR_ID) {
         out->reason[i] = ADPICK_R_NO_VENDOR;
         continue;
      }
      out->candidate_count++;
      if (out->chosen < 0) {
         out->reason[i] = ADPICK_R_SELECTED;
         out->chosen = i;
      } else {
         out->reason[i] = ADPICK_R_CANDIDATE;
      }
   }
   /* 同一理由的出现次序：第一次出现是 1，后面的记住第一次出现的序号。
    * 调用方据此只把理由写一遍，其余只写计数。 */
   for (i = 0; i < n; ++i) {
      int first = i;
      int times = 0;
      for (j = 0; j <= i; ++j) {
         if (out->reason[j] == out->reason[i]) {
            ++times;
            if (first == i) {
               first = j;
            }
         }
      }
      out->first_of_reason[i] = first;
      out->repeat[i] = times;
   }
}

/*
 * 选中的适配器 LUID：选了适配器时取它的 LUID，没选到时 have=0。缺省路径用它，
 * 显式指定 LUID 时由调用方把点名的 LUID 填进同样的结构，两边随后走同一个比较。
 */
static inline adpick_luid
adpick_selected_luid(const adpick_adapter *list, const adpick_result *r)
{
   adpick_luid l = { 0, 0, 0 };
   if (r->chosen >= 0 && r->chosen < ADPICK_MAX_ADAPTERS) {
      l.high = list[r->chosen].luid_high;
      l.low = list[r->chosen].luid_low;
      l.have = 1;
   }
   return l;
}

/*
 * 判显示器是否属于选中的适配器。只比 LUID，不看说明、厂商号与适配器类型：显示器
 * 所属适配器由 D3DKMTOpenAdapterFromGdiDisplayName 给出，两个 LUID 都已知时才可能
 * 判出相同或不同；有一边未知时由调用方定退路（显示器一侧未知按说明名判，没有选中
 * 的适配器时判为别人的），并把原因写进理由。
 */
static inline adpick_own
adpick_judge_own(adpick_luid monitor, adpick_luid selected)
{
   if (!monitor.have) {
      return ADPICK_OWN_NO_MONITOR_LUID;
   }
   if (!selected.have) {
      return ADPICK_OWN_NO_SELECTION;
   }
   if (monitor.high == selected.high && monitor.low == selected.low) {
      return ADPICK_OWN_SAME;
   }
   return ADPICK_OWN_OTHER;
}

/* 理由的英文短语（程序输出的字符串用英文） */
static inline const char *
adpick_reason_text(adpick_reason r, int type_query_ok)
{
   switch (r) {
   case ADPICK_R_SELECTED:
      return type_query_ok ? "render supported and RK3588" : "RK3588 (adapter type not queried)";
   case ADPICK_R_CANDIDATE:
      return type_query_ok ? "also RK3588, lower index selected"
                            : "also RK3588, lower index selected (adapter type not queried)";
   case ADPICK_R_INDIRECT_DISPLAY:
      return "indirect display device";
   case ADPICK_R_NO_RENDER:
      return "render not supported";
   case ADPICK_R_NO_NAME:
      return "not RK3588";
   case ADPICK_R_NO_VENDOR:
      return "vendor is not 0x50434b52";
   default:
      return "?";
   }
}

#endif /* GPUWIN_ADAPTERPICK_H */
