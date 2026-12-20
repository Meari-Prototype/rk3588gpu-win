/*
 * gpu-win/mesa/tests/vkinterop/vkinterop_adapter.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：TST-BRD-PROBE
 *
 * 用途：vkinterop 选 D3D 适配器。基本两向核对与 -ext 各组共用这一个函数，规则取图形探针公共的
 * 选法 tests/common/adapterpick.h：间接显示设备与不支持渲染的适配器排除；说明含 RK3588 且
 * 厂商号为 0x50434b52 的适配器是候选，多个时取序号最小的。开发板上虚拟显示器（间接显示驱动）
 * 的适配器与 GPU 的适配器说明、厂商号相同，且在 DXGI 里排在前面；按"第一个非软件适配器"选会选中
 * 虚拟显示器，D3D 设备与 Vulkan 物理设备的 LUID 对不上。
 *
 * 退路：没有候选（电脑上是别家显卡）时取第一个支持渲染、不是间接显示设备的非软件适配器并打一行
 * NOTE；-warp 时取软件适配器，
 * 不走公共选法。
 *
 * D3DKMT 调用方式：vkinterop.exe 不链接 gdi32.lib。适配器类型查询用到的三个 D3DKMT 入口在运行时
 * 经 GetModuleHandleA("gdi32.dll")（未加载时 LoadLibraryA）与 GetProcAddress 解析；入口取不到时
 * 按"类型查询失败"处理，适配器不被排除，只按说明与厂商号判。
 */
#ifndef VKINTEROP_ADAPTER_H
#define VKINTEROP_ADAPTER_H

#ifndef _NTDEF_
typedef LONG NTSTATUS; /* d3dkmthk.h 依赖 NTSTATUS，windows.h 默认不提供该类型定义 */
#endif
#include <d3dkmthk.h>
#include "../common/adapterpick.h"

/* 查一个适配器的类型位（D3DKMT_ADAPTERTYPE.Value）。成功返回 0，失败返回 NTSTATUS；
 * 入口缺失时返回 STATUS_PROCEDURE_NOT_FOUND（0xC000007A）。 */
static uint32_t
vki_adapter_type_bits(LUID luid, uint32_t *bits)
{
   HMODULE gdi = GetModuleHandleA("gdi32.dll");
   if (gdi == NULL) {
      gdi = LoadLibraryA("gdi32.dll");
   }
   if (gdi == NULL) {
      return 0xC000007Au;
   }
   PFND3DKMT_OPENADAPTERFROMLUID open_luid =
      (PFND3DKMT_OPENADAPTERFROMLUID)(void *)GetProcAddress(gdi, "D3DKMTOpenAdapterFromLuid");
   PFND3DKMT_QUERYADAPTERINFO query =
      (PFND3DKMT_QUERYADAPTERINFO)(void *)GetProcAddress(gdi, "D3DKMTQueryAdapterInfo");
   PFND3DKMT_CLOSEADAPTER close_adapter = (PFND3DKMT_CLOSEADAPTER)(void *)GetProcAddress(gdi, "D3DKMTCloseAdapter");
   if (open_luid == NULL || query == NULL || close_adapter == NULL) {
      return 0xC000007Au;
   }

   D3DKMT_OPENADAPTERFROMLUID oa;
   memset(&oa, 0, sizeof(oa));
   oa.AdapterLuid = luid;
   NTSTATUS st = open_luid(&oa);
   if (st != 0) {
      return (uint32_t)st;
   }
   D3DKMT_ADAPTERTYPE at;
   memset(&at, 0, sizeof(at));
   D3DKMT_QUERYADAPTERINFO q;
   memset(&q, 0, sizeof(q));
   q.hAdapter = oa.hAdapter;
   q.Type = KMTQAITYPE_ADAPTERTYPE;
   q.pPrivateDriverData = &at;
   q.PrivateDriverDataSize = (UINT)sizeof(at);
   st = query(&q);
   D3DKMT_CLOSEADAPTER ca;
   memset(&ca, 0, sizeof(ca));
   ca.hAdapter = oa.hAdapter;
   (void)close_adapter(&ca);
   if (st != 0) {
      return (uint32_t)st;
   }
   *bits = (uint32_t)at.Value;
   return 0;
}

/*
 * 枚举 factory 的适配器并选一个。每个适配器打一行（前缀 prefix）：SELECT、EXCLUDE 或 NOTE，带序号、
 * 说明、LUID、类型位与理由。选中的适配器经 adapter_out 交出（调用方负责 Release），LUID 写进
 * luid_out，说明写进 name。没有可选的适配器时返回 0，name 保持原值。
 */
static int
vki_pick_adapter(IDXGIFactory1 *factory, int warp, const char *prefix, IDXGIAdapter1 **adapter_out, LUID *luid_out,
                 char *name, size_t namesz)
{
   IDXGIAdapter1 *ads[ADPICK_MAX_ADAPTERS];
   DXGI_ADAPTER_DESC1 descs[ADPICK_MAX_ADAPTERS];
   char names[ADPICK_MAX_ADAPTERS][128];
   adpick_adapter list[ADPICK_MAX_ADAPTERS];
   adpick_result res;
   int n = 0;
   int chosen = -1;

   *adapter_out = NULL;
   memset(luid_out, 0, sizeof(*luid_out));
   memset(list, 0, sizeof(list));
   while (n < ADPICK_MAX_ADAPTERS) {
      IDXGIAdapter1 *a = NULL;
      if (factory->lpVtbl->EnumAdapters1(factory, (UINT)n, &a) != S_OK || a == NULL) {
         break;
      }
      memset(&descs[n], 0, sizeof(descs[n]));
      a->lpVtbl->GetDesc1(a, &descs[n]);
      snprintf(names[n], sizeof(names[n]), "%S", descs[n].Description);
      ads[n] = a;
      list[n].desc = names[n];
      list[n].vendor_id = descs[n].VendorId;
      list[n].luid_high = (uint32_t)descs[n].AdapterLuid.HighPart;
      list[n].luid_low = descs[n].AdapterLuid.LowPart;
      list[n].type_query_status = vki_adapter_type_bits(descs[n].AdapterLuid, &list[n].type_bits);
      list[n].type_query_ok = list[n].type_query_status == 0;
      n++;
   }

   if (warp) {
      /* -warp：取第一个软件适配器（Microsoft Basic Render Driver），不走公共选法 */
      for (int i = 0; i < n && chosen < 0; i++) {
         if (descs[i].Flags & DXGI_ADAPTER_FLAG_SOFTWARE) {
            chosen = i;
         }
      }
      for (int i = 0; i < n; i++) {
         printf("%s%s adapter[%d]: \"%s\" luid=0x%08x:0x%08x flags=0x%x reason=%s\n", prefix,
                i == chosen ? "SELECT" : "EXCLUDE", i, names[i], list[i].luid_high, list[i].luid_low,
                (unsigned)descs[i].Flags, i == chosen ? "-warp, software adapter" : "-warp, not selected");
      }
   } else {
      adpick_select(list, n, &res);
      for (int i = 0; i < n; i++) {
         const char *kind = i == res.chosen ? "SELECT" : res.reason[i] == ADPICK_R_CANDIDATE ? "NOTE" : "EXCLUDE";
         char tbuf[16];
         if (list[i].type_query_ok) {
            snprintf(tbuf, sizeof(tbuf), "0x%04x", list[i].type_bits);
         } else {
            snprintf(tbuf, sizeof(tbuf), "?");
         }
         if (res.repeat[i] == 1) {
            printf("%s%s adapter[%d]: \"%s\" luid=0x%08x:0x%08x type=%s reason=%s\n", prefix, kind, i, names[i],
                   list[i].luid_high, list[i].luid_low, tbuf,
                   adpick_reason_text(res.reason[i], list[i].type_query_ok));
         } else {
            printf("%s%s adapter[%d]: \"%s\" luid=0x%08x:0x%08x type=%s reason=same as adapter[%d] (%d)\n", prefix,
                   kind, i, names[i], list[i].luid_high, list[i].luid_low, tbuf, res.first_of_reason[i],
                   res.repeat[i]);
         }
         if (!list[i].type_query_ok) {
            printf("%sNOTE adapter[%d]: adapter type query failed 0x%08x\n", prefix, i, list[i].type_query_status);
         }
      }
      chosen = res.chosen;
      if (chosen < 0) {
         /* 没有本驱动的适配器（电脑上是别家显卡）：退到第一个非软件适配器。间接显示设备与不支持渲染的
          * 适配器仍排除（电脑上的虚拟显示器也与真显卡同名）。 */
         for (int i = 0; i < n && chosen < 0; i++) {
            if ((descs[i].Flags & DXGI_ADAPTER_FLAG_SOFTWARE) == 0 && res.reason[i] != ADPICK_R_INDIRECT_DISPLAY &&
                res.reason[i] != ADPICK_R_NO_RENDER) {
               chosen = i;
            }
         }
         if (chosen >= 0) {
            printf("%sNOTE: no RK3588 render adapter; using the first hardware adapter[%d]\n", prefix, chosen);
         }
      }
   }

   for (int i = 0; i < n; i++) {
      if (i != chosen) {
         ads[i]->lpVtbl->Release(ads[i]);
      }
   }
   if (chosen < 0) {
      return 0;
   }
   *adapter_out = ads[chosen];
   *luid_out = descs[chosen].AdapterLuid;
   snprintf(name, namesz, "%s", names[chosen]);
   return 1;
}

#endif /* VKINTEROP_ADAPTER_H */
