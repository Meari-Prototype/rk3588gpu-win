/*
 * gpu-win/mesa/tests/common/adapterpick_test.c：公共选法（adapterpick.h）的电脑单测。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：TST-BRD-PROBE
 *
 * 覆盖：开发板上的三个适配器（虚拟显示器在 GPU 之后、在 GPU 之前各一组）、只有间接
 * 显示设备、适配器类型查询失败、电脑上的 NVIDIA 加基本渲染驱动、两个候选、虚拟显示器
 * 的类型查询失败、INF 现行的设备说明（不带 "(WDDM render-only)"）；另按开发板实测的
 * 两台显示器与两个 LUID 判"显示器是否属于选中的适配器"（adpick_selected_luid 与
 * adpick_judge_own），缺省路径与点名 LUID 各一组。
 *
 * 输入里的说明、厂商号、设备号与 LUID 按开发板上实际收到的值照抄：两台显示器
 * \\.\DISPLAY14 与 \\.\DISPLAY15 所属适配器的 LUID 是 0x0044cc73，虚拟显示器的适配器是
 * 0x00014de4（开发板实测）。
 * 适配器类型位也是实测值：开发板的 GPU 适配器 0x010b、间接显示适配器 0x0342。
 * 电脑上的取值见 docs/testing/board/graphics-probes/testing.md。
 *
 * 只依赖 adapterpick.h（纯函数），不调任何系统接口。
 */
#include <stdio.h>
#include <string.h>

#include "adapterpick.h"
#include "probe_umd_id.h"

/* 开发板上实测到的适配器（照抄板上的原文）。说明来自当时驱动包 INF 的 Gpu.DeviceDesc */
#define BOARD_GPU_DESC    "RK3588 Mali-G610 GPU (WDDM render-only)"
/* driver/rk3588gpu.inf 现行的 Gpu.DeviceDesc。DXGI 给虚拟显示器的适配器取同一个说明 */
#define INF_GPU_DESC      "RK3588 GPU"
#define BOARD_GPU_VENDOR  0x50434b52u
#define BOARD_GPU_DEVICE  0x35303033u
#define BOARD_GPU_LUID_LO 0x009a8a9du
#define BOARD_IDD_LUID_LO 0x00018537u

/* 开发板实测的另一组 LUID 与两台显示器的设备名 */
#define BOARD_T2_GPU_LUID_LO 0x0044cc73u
#define BOARD_T2_IDD_LUID_LO 0x00014de4u
#define BOARD_T2_MON1_DEV    "\\\\.\\DISPLAY14"
#define BOARD_T2_MON2_DEV    "\\\\.\\DISPLAY15"

#define BOARD_BASIC_DESC    "Microsoft Basic Render Driver"
#define BOARD_BASIC_VENDOR  0x1414u
#define BOARD_BASIC_DEVICE  0x008cu
#define BOARD_BASIC_LUID_LO 0x0000ef4bu

/* 电脑上实测到的适配器（本机 d3d11probe -presentcaps 的枚举结果） */
#define PC_NVIDIA_DESC    "NVIDIA GeForce RTX 4070 SUPER"
#define PC_NVIDIA_VENDOR  0x10deu
#define PC_NVIDIA_DEVICE  0x2783u
#define PC_NVIDIA_LUID_LO 0x000140feu

#define PC_BASIC_DESC    "Microsoft Basic Render Driver"
#define PC_BASIC_VENDOR  0x1414u
#define PC_BASIC_DEVICE  0x008cu
#define PC_BASIC_LUID_LO 0x000152ebu

/* 适配器类型位（实测值：位序的位义见 adapterpick.h 文件头） */
#define TYPE_GPU   0x010bu /* 开发板的 GPU 适配器：render + display + post + ACG */
/* 开发板的 GPU 适配器：render + display + post + ACG + set timings
 * （kmtprobe enum 的 type=0x30B，开发板实测） */
#define TYPE_GPU_30 0x030bu
#define TYPE_IDD   0x0342u /* 间接显示适配器：display + indirect display + ACG + set timings */
#define TYPE_BASIC 0x0105u /* 基本渲染驱动（Microsoft Basic Render Driver）：render + software + ACG */
#define TYPE_NVIDIA 0x031bu /* 电脑的 NVIDIA 主适配器：render + display + post + hybrid discrete + ACG + set timings */

static int g_pass = 0;
static int g_fail = 0;

/* 组一个适配器 */
static adpick_adapter
mk(const char *desc, uint32_t vendor, uint32_t luid_lo, uint32_t type_bits, int query_ok, uint32_t status)
{
   adpick_adapter a;
   memset(&a, 0, sizeof(a));
   a.desc = desc;
   a.vendor_id = vendor;
   a.luid_high = 0;
   a.luid_low = luid_lo;
   a.type_bits = type_bits;
   a.type_query_ok = query_ok;
   a.type_query_status = status;
   return a;
}

static void
expect(int ok, const char *what)
{
   if (ok) {
      ++g_pass;
      printf("TEST %s PASS\n", what);
   } else {
      ++g_fail;
      printf("TEST %s FAIL\n", what);
   }
}

static void
dump(const char *name, const adpick_adapter *list, int n, const adpick_result *r)
{
   int i;
   printf("CASE %s chosen=%d candidates=%d\n", name, r->chosen, r->candidate_count);
   for (i = 0; i < n; ++i) {
      printf("    adapter[%d]: \"%s\" vendor=0x%08x luid=0x%08x:0x%08x type=0x%04x%s reason=%s repeat=%d first=%d\n",
             i, list[i].desc, list[i].vendor_id, list[i].luid_high, list[i].luid_low, list[i].type_bits,
             list[i].type_query_ok ? "" : " type_query_failed",
             adpick_reason_text(r->reason[i], list[i].type_query_ok), r->repeat[i], r->first_of_reason[i]);
   }
}

/* 判 ours 的结果的名字，与探针的 ours= 含义相同：只有 LUID 相同算本驱动 */
static const char *
own_name(adpick_own o)
{
   switch (o) {
   case ADPICK_OWN_SAME:
      return "ours";
   case ADPICK_OWN_OTHER:
      return "not-ours";
   case ADPICK_OWN_NO_MONITOR_LUID:
      return "monitor-luid-unknown";
   case ADPICK_OWN_NO_SELECTION:
      return "no-selection";
   }
   return "?";
}

/* 打一行显示器与选中 LUID 的比较结果（设备名照抄板上的 GDI 设备名） */
static void
dump_own(const char *dev, adpick_luid mon, adpick_luid sel, adpick_own o)
{
   printf("    mon=%s luid=0x%08x:0x%08x selected=0x%08x:0x%08x ours=%s\n", dev, mon.high, mon.low, sel.high,
          sel.low, own_name(o));
}

int
main(void)
{
   adpick_adapter list[ADPICK_MAX_ADAPTERS];
   adpick_result r;
   adpick_luid sel, mon;
   adpick_own own;
   int n;

   /* 用例 1：开发板的三个适配器，虚拟显示器在 GPU 之后 */
   memset(list, 0, sizeof(list));
   list[0] = mk(BOARD_GPU_DESC, BOARD_GPU_VENDOR, BOARD_GPU_LUID_LO, TYPE_GPU, 1, 0);
   list[1] = mk(BOARD_GPU_DESC, BOARD_GPU_VENDOR, BOARD_IDD_LUID_LO, TYPE_IDD, 1, 0);
   list[2] = mk(BOARD_BASIC_DESC, BOARD_BASIC_VENDOR, BOARD_BASIC_LUID_LO, TYPE_BASIC, 1, 0);
   n = 3;
   adpick_select(list, n, &r);
   dump("board-gpu-first", list, n, &r);
   expect(r.chosen == 0, "board-gpu-first picks gpu");
   expect(r.reason[0] == ADPICK_R_SELECTED, "board-gpu-first gpu selected");
   expect(r.reason[1] == ADPICK_R_INDIRECT_DISPLAY, "board-gpu-first idd excluded");
   expect(r.reason[2] == ADPICK_R_NO_NAME, "board-gpu-first basic excluded");
   expect(r.candidate_count == 1, "board-gpu-first one candidate");

   /* 用例 2：开发板的三个适配器，虚拟显示器在 GPU 之前 */
   memset(list, 0, sizeof(list));
   list[0] = mk(BOARD_GPU_DESC, BOARD_GPU_VENDOR, BOARD_IDD_LUID_LO, TYPE_IDD, 1, 0);
   list[1] = mk(BOARD_GPU_DESC, BOARD_GPU_VENDOR, BOARD_GPU_LUID_LO, TYPE_GPU, 1, 0);
   list[2] = mk(BOARD_BASIC_DESC, BOARD_BASIC_VENDOR, BOARD_BASIC_LUID_LO, TYPE_BASIC, 1, 0);
   n = 3;
   adpick_select(list, n, &r);
   dump("board-idd-first", list, n, &r);
   expect(r.chosen == 1, "board-idd-first picks gpu");
   expect(r.reason[0] == ADPICK_R_INDIRECT_DISPLAY, "board-idd-first idd excluded");
   expect(r.reason[1] == ADPICK_R_SELECTED, "board-idd-first gpu selected");
   expect(r.reason[2] == ADPICK_R_NO_NAME, "board-idd-first basic excluded");

   /* 用例 3：只有间接显示设备 */
   memset(list, 0, sizeof(list));
   list[0] = mk(BOARD_GPU_DESC, BOARD_GPU_VENDOR, BOARD_IDD_LUID_LO, TYPE_IDD, 1, 0);
   n = 1;
   adpick_select(list, n, &r);
   dump("only-indirect", list, n, &r);
   expect(r.chosen == -1, "only-indirect picks nothing");
   expect(r.reason[0] == ADPICK_R_INDIRECT_DISPLAY, "only-indirect excluded");
   expect(r.candidate_count == 0, "only-indirect no candidate");

   /* 用例 4：适配器类型查询失败——不排除该适配器 */
   memset(list, 0, sizeof(list));
   list[0] = mk(BOARD_GPU_DESC, BOARD_GPU_VENDOR, BOARD_GPU_LUID_LO, 0, 0, 0xc0000001u);
   n = 1;
   adpick_select(list, n, &r);
   dump("type-query-failed", list, n, &r);
   expect(r.chosen == 0, "type-query-failed still picks gpu");
   expect(r.reason[0] == ADPICK_R_SELECTED, "type-query-failed not excluded");
   expect(strcmp(adpick_reason_text(r.reason[0], list[0].type_query_ok),
                 "RK3588 (adapter type not queried)") == 0,
          "type-query-failed reason says not queried");

   /* 用例 5：电脑上的 NVIDIA 加基本渲染驱动 */
   memset(list, 0, sizeof(list));
   list[0] = mk(PC_NVIDIA_DESC, PC_NVIDIA_VENDOR, PC_NVIDIA_LUID_LO, TYPE_NVIDIA, 1, 0);
   list[1] = mk(PC_BASIC_DESC, PC_BASIC_VENDOR, PC_BASIC_LUID_LO, TYPE_BASIC, 1, 0);
   n = 2;
   adpick_select(list, n, &r);
   dump("pc-nvidia-basic", list, n, &r);
   expect(r.chosen == -1, "pc-nvidia-basic picks nothing");
   expect(r.reason[0] == ADPICK_R_NO_NAME, "pc-nvidia-basic nvidia excluded");
   expect(r.reason[1] == ADPICK_R_NO_NAME, "pc-nvidia-basic basic excluded");
   expect(r.repeat[1] == 2 && r.first_of_reason[1] == 0, "pc-nvidia-basic same reason counted");

   /* 用例 6：两个都合规则的适配器，取序号最小的 */
   memset(list, 0, sizeof(list));
   list[0] = mk(BOARD_GPU_DESC, BOARD_GPU_VENDOR, BOARD_GPU_LUID_LO, TYPE_GPU, 1, 0);
   list[1] = mk(BOARD_GPU_DESC, BOARD_GPU_VENDOR, BOARD_IDD_LUID_LO, TYPE_GPU, 1, 0);
   n = 2;
   adpick_select(list, n, &r);
   dump("two-candidates", list, n, &r);
   expect(r.chosen == 0, "two-candidates picks lower index");
   expect(r.reason[1] == ADPICK_R_CANDIDATE, "two-candidates other is candidate");
   expect(r.candidate_count == 2, "two-candidates two candidates");

   /* 用例 7：虚拟显示器的类型查询失败——按规则不排除它，于是它成了候选 */
   memset(list, 0, sizeof(list));
   list[0] = mk(BOARD_GPU_DESC, BOARD_GPU_VENDOR, BOARD_IDD_LUID_LO, 0, 0, 0xc0000001u);
   list[1] = mk(BOARD_GPU_DESC, BOARD_GPU_VENDOR, BOARD_GPU_LUID_LO, TYPE_GPU, 1, 0);
   n = 2;
   adpick_select(list, n, &r);
   dump("idd-type-query-failed", list, n, &r);
   expect(r.chosen == 0, "idd-type-query-failed not excluded");
   expect(r.reason[1] == ADPICK_R_CANDIDATE, "idd-type-query-failed gpu becomes candidate");

   /* 用例 8：开发板实测的两个适配器，缺省路径选中的 LUID 是 GPU 的 0x0044cc73。
    * 两台显示器（DISPLAY14/15）所属适配器的 LUID 都与它相同，两台都算本驱动。
    * 这一组核对两台显示器同属本驱动：比较必须用选法结果里的下标，缺省路径下两台都判 ours=1。 */
   memset(list, 0, sizeof(list));
   list[0] = mk(BOARD_GPU_DESC, BOARD_GPU_VENDOR, BOARD_T2_GPU_LUID_LO, TYPE_GPU, 1, 0);
   list[1] = mk(BOARD_GPU_DESC, BOARD_GPU_VENDOR, BOARD_T2_IDD_LUID_LO, TYPE_IDD, 1, 0);
   n = 2;
   adpick_select(list, n, &r);
   sel = adpick_selected_luid(list, &r);
   printf("CASE board-t2-default chosen=%d selected=0x%08x:0x%08x\n", r.chosen, sel.high, sel.low);
   expect(r.chosen == 0, "board-t2-default picks gpu");
   expect(sel.have && sel.high == 0 && sel.low == BOARD_T2_GPU_LUID_LO, "board-t2-default selected luid is the gpu");
   mon.high = 0;
   mon.low = BOARD_T2_GPU_LUID_LO;
   mon.have = 1;
   own = adpick_judge_own(mon, sel);
   dump_own(BOARD_T2_MON1_DEV, mon, sel, own);
   expect(own == ADPICK_OWN_SAME, "board-t2-default mon1 is ours");
   own = adpick_judge_own(mon, sel);
   dump_own(BOARD_T2_MON2_DEV, mon, sel, own);
   expect(own == ADPICK_OWN_SAME, "board-t2-default mon2 is ours");

   /* 用例 9：显式点 GPU 的 LUID（-luid 0:44cc73），选中的 LUID 与缺省路径相同，
    * 两台显示器的结论也相同 */
   sel.high = 0;
   sel.low = BOARD_T2_GPU_LUID_LO;
   sel.have = 1;
   own = adpick_judge_own(mon, sel);
   dump_own(BOARD_T2_MON2_DEV, mon, sel, own);
   expect(own == ADPICK_OWN_SAME, "board-t2-luid-gpu mon is ours");

   /* 用例 10：显式点虚拟显示器的 LUID（-luid 0:14de4）：两台显示器不属于该适配器 */
   sel.high = 0;
   sel.low = BOARD_T2_IDD_LUID_LO;
   sel.have = 1;
   own = adpick_judge_own(mon, sel);
   dump_own(BOARD_T2_MON1_DEV, mon, sel, own);
   expect(own == ADPICK_OWN_OTHER, "board-t2-luid-idd mon1 is not ours");
   own = adpick_judge_own(mon, sel);
   dump_own(BOARD_T2_MON2_DEV, mon, sel, own);
   expect(own == ADPICK_OWN_OTHER, "board-t2-luid-idd mon2 is not ours");

   /* 用例 11：没有选中的适配器（电脑上五个适配器全部被排除） */
   sel.high = 0;
   sel.low = 0;
   sel.have = 0;
   own = adpick_judge_own(mon, sel);
   dump_own(BOARD_T2_MON1_DEV, mon, sel, own);
   expect(own == ADPICK_OWN_NO_SELECTION, "board-t2-no-selection");

   /* 用例 12：显示器所属适配器的 LUID 查询失败 */
   mon.high = 0;
   mon.low = 0;
   mon.have = 0;
   sel.high = 0;
   sel.low = BOARD_T2_GPU_LUID_LO;
   sel.have = 1;
   own = adpick_judge_own(mon, sel);
   dump_own(BOARD_T2_MON1_DEV, mon, sel, own);
   expect(own == ADPICK_OWN_NO_MONITOR_LUID, "board-t2-monitor-luid-unknown");

   /* 用例 13：INF 改了设备说明之后的三个适配器（厂商号与 LUID 同用例 1）。GPU 的类型位取开发板较新的实测值
    * 0x030b（多了 set timings，见 TYPE_GPU_30）。选法只认说明里的 RK3588 与厂商号，结论与用例 1 相同 */
   memset(list, 0, sizeof(list));
   list[0] = mk(INF_GPU_DESC, BOARD_GPU_VENDOR, BOARD_GPU_LUID_LO, TYPE_GPU_30, 1, 0);
   list[1] = mk(INF_GPU_DESC, BOARD_GPU_VENDOR, BOARD_IDD_LUID_LO, TYPE_IDD, 1, 0);
   list[2] = mk(BOARD_BASIC_DESC, BOARD_BASIC_VENDOR, BOARD_BASIC_LUID_LO, TYPE_BASIC, 1, 0);
   n = 3;
   adpick_select(list, n, &r);
   dump("inf-desc-gpu-first", list, n, &r);
   expect(r.chosen == 0, "inf-desc-gpu-first picks gpu");
   expect(r.reason[1] == ADPICK_R_INDIRECT_DISPLAY, "inf-desc-gpu-first idd excluded");
   expect(r.candidate_count == 1, "inf-desc-gpu-first one candidate");

   /* 用例 14：probe_umd_id.h 自包含 SHA-256（NIST FIPS 180-4 向量）与目标 UMD/ICD 匹配、文件哈希自报 */
   {
      static const struct {
         const char *in;
         const char *want;
      } vecs[] = {
         { "", "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855" },
         { "abc", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad" },
         { "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq",
           "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1" },
      };
      unsigned vi;
      for (vi = 0; vi < sizeof(vecs) / sizeof(vecs[0]); ++vi) {
         probe_sha256_ctx sc;
         uint8_t dig[32];
         char hex[65];
         probe_sha256_init(&sc);
         probe_sha256_update(&sc, vecs[vi].in, strlen(vecs[vi].in));
         probe_sha256_final(&sc, dig);
         probe_sha256_hex(dig, hex);
         expect(strcmp(hex, vecs[vi].want) == 0, "probe_umd_id sha256 fips vector");
      }
      expect(probe_umd_is_target("rk3588gpu_umd.dll", "d3d") == 1, "probe_umd_id target d3d shim");
      expect(probe_umd_is_target("RK3588GPU_UMD_ARM64.DLL", "d3d") == 1, "probe_umd_id target d3d arm64 ci");
      expect(probe_umd_is_target("rk3588gpu_umd12_arm64.dll", "d3d12") == 1, "probe_umd_id target d3d12");
      expect(probe_umd_is_target("vulkan_panfrost.dll", "vk") == 1, "probe_umd_id target vk icd");
      expect(probe_umd_is_target("vulkan_panfrost_arm64.dll", "vk") == 1, "probe_umd_id target vk entity");
      expect(probe_umd_is_target("libgallium_wgl.dll", "vk") == 1, "probe_umd_id target gl wgl");
      expect(probe_umd_is_target("kernel32.dll", "all") == 0, "probe_umd_id ignores system dll");
      expect(probe_umd_is_target("vulkan_panfrost.dll", "d3d") == 0, "probe_umd_id d3d excludes vk");
#ifdef _WIN32
      {
         wchar_t self_path[1024];
         char self_hex[65];
         DWORD slen = GetModuleFileNameW(NULL, self_path, (DWORD)(sizeof(self_path) / sizeof(self_path[0])));
         expect(slen > 0 && probe_umd_sha256_file_w(self_path, self_hex) == 1 && strlen(self_hex) == 64u,
                "probe_umd_id sha256 reads own exe");
         (void)probe_umd_report("all");
      }
#endif
   }

   printf("RESULT pass=%d fail=%d exit=%d\n", g_pass, g_fail, g_fail == 0 ? 0 : 1);
   return g_fail == 0 ? 0 : 1;
}
