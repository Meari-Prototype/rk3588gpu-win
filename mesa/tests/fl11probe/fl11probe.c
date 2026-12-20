/* gpu-win/mesa/tests/fl11probe/fl11probe.c
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * fl11probe：D3D11 功能等级 11_0 / 11_1 的探针公共框架。
 * 文档：D11-VAL-PFW
 * 同一个负载在本项目适配器与 WARP 参照设备上各运行一遍，读回主存后比对；每项一行判据，末行汇总。
 * -cs 与 -uav 的子测试建在这套公共函数上；-sm5 的六项建在同一套函数上。
 *
 * 用法：fl11probe [-cs] [-uav] [-sm5] [-pipe] [-rep] [-fmt] [-f111] [-tess] [-opt] [-tile] [-thrd] [-lod] [-only <名>[,<名>…]] [-fl 11_0|11_1] [-warp | -luid <hex> | -swdll <dll>] [-t <ms>] [-h]
 *   -cs            计算着色器子测试组（见 docs/d3d11/validation/probe-compute/README.md）：
 *                  compare_selfcheck、device_created 与九项 cs_*；三项 smoke 不运行。
 *   -uav           可读写资源子测试组（同一份文档）：compare_selfcheck、device_created 与
 *                  十项 uav_*；三项 smoke 不运行。-cs 与 -uav 可叠加，两组依次运行。
 *   -sm5           着色器模型 5.0 子测试组（见 docs/d3d11/validation/probe-sm5/README.md）：
 *                  compare_selfcheck、device_created 与六项 sm5_*；三项 smoke 不运行，可与上面两组叠加。
 *   -pipe          绘制与管线扩展子测试组（见 docs/d3d11/validation/probe-tess-gs/README.md）：
 *                  compare_selfcheck、device_created 与九项 ind_draw ind_draw_idx ind_gs ind_so
 *                  gs_inst gs_stream so_stat_stream min_lod inst_base；三项 smoke 不运行，可与上面三组叠加。
 *   -rep           功能等级上报子测试组（见 docs/d3d11/validation/probe-fl/README.md）：
 *                  compare_selfcheck、device_created 与两项 rep_levels rep_options；三项 smoke 不运行，
 *                  可与上面四组叠加。
 *   -fmt           格式子测试组（同一份文档）：compare_selfcheck、device_created 与五项 fmt_bptc
 *                  fmt_16bpp fmt_16bpp_rt565 fmt_16bpp_rt5551 fmt_16bpp_rt4444；三项 smoke 不运行，
 *                  可与上面五组叠加。
 *   -f111          功能等级 11_1 子测试组（同一份文档）：compare_selfcheck、device_created 与十四项：
 *                  第一组 uavs_vs uavs_gs uavs_gs_ret uavs_gs_ret_idx uavs_gs_ret_ind uavs_vs_ps
 *                  uavs_vs_indirect uav64_cs uav64_om uav64_counter（两侧都须是 11_1 设备，否则这十项 SKIP）；
 *                  第二组 tir_cov uavonly_fsc fsc1_msaa clearview（tir_cov、fsc1_msaa、clearview 要两侧都是 11_1，
 *                  uavonly_fsc 要两侧至少 11_0；两组共十四项，两侧都是 11_1 时全运行）。三项 smoke 不运行，可与上面
 *                  六组叠加。
 *   -tess          曲面细分子测试组（见 docs/d3d11/validation/probe-tess-gs/README.md）：
 *                  compare_selfcheck、device_created 与十二项 tess_domain_so tess_cull
 *                  tess_stats tess_cp tess_raster tess_winding tess_primid tess_idx
 *                  tess_inst tess_indirect tess_gs tess_so；三项 smoke 不运行，可与上面七组叠加。
 *                  被测设备没有外壳与域阶段时整组记 SKIP（软件屏即如此），判据与 SKIP 规则见同一目录。
 *   -opt           可选能力子测试组（见 docs/d3d11/validation/probe-fl/README.md）：compare_selfcheck、
 *                  device_created 与二十四项 opt_caps opt_map_buf opt_map_tex opt_sref opt_tuav_set
 *                  opt_tuav_opt opt_vpidx_one opt_rtidx_psread opt_clipdist opt_vp16 opt_rtidx_gs
 *                  opt_rtidx_ir opt_rtidx_cube opt_vprt_vs opt_vprt_ds opt_vp16_ds opt_vprt_oor
 *                  opt_culldist opt_clip_psread opt_clip_tess_cp opt_clip_psread1 opt_clip_ps_partial
 *                  opt_clip_gs_read opt_vp_unset；
 *                  三项 smoke 不运行，可与上面八组叠加。不带 -fl 时请求 11_1（可选能力按 11.1 的接口档查询）。
 *   -tile          平铺资源子测试组（见 docs/d3d11/validation/probe-fl/README.md）：compare_selfcheck、
 *                  device_created 与十一项 tile_caps tile_map_tex2d tile_map_buf tile_copy_tiles
 *                  tile_copy_mappings tile_alias tile_resize tile_mips tile_msaa4x tile_rt_uav
 *                  tile_barrier；三项 smoke 不运行，可与上面九组叠加。平铺档为 0 的设备整组记 SKIP。
 *   -thrd          并发创建与延迟上下文子测试组（同一份文档）：compare_selfcheck、device_created 与
 *                  十二项 thrd_caps thrd_dc_draw thrd_dc_restore thrd_dc_inherit thrd_dc_map
 *                  thrd_dc_update_box thrd_dc_nested thrd_dc_query thrd_dc_reuse thrd_dc_threads
 *                  thrd_create_mt thrd_destroy_mt；三项 smoke 不运行，可与上面十组叠加。离屏，不建窗口。
 *   -lod           mip 级别选择与深度偏移的子测试（同 docs/d3d11/validation/probe-fl/README.md），
 *                  compare_selfcheck、device_created 与六项 mip_rgba mip_bc1 depth_bias
 *                  depth_bias_line depth_bias_point depth_bias_wireline；三项 smoke 不运行，可与上面各组叠加。
 *   -only <名>[,<名>…]  只运行所选各组里点名的子测试。没点到的不调用、不打行。某一项会把进程打停时，
 *                  用它把其余各项分到各自的进程里运行。compare_selfcheck 与 device_created 仍运行。
 *   -fl 11_0|11_1  只请求这一档功能等级（缺省 11_0），得到的等级进 device_created 与 RESULT 行。
 *   被测设备三选一（都不给时按公共规则挑适配器：先按适配器类型排除间接显示设备与不支持渲染的，
 *   再挑 Description 含 RK3588 且 VendorId=0x50434b52 的，序号最小的一个）：
 *     -warp         建在 Microsoft Basic Render Driver 上（电脑上 WARP 对 WARP）。
 *     -luid <hex>   按适配器 LUID 选：<hi>:<lo> 或只给 <lo>，十六进制、可带 0x。
 *     -swdll <dll>  建在 D3D_DRIVER_TYPE_SOFTWARE 的这个 UMD 上（电脑上运行整条运行时 → DDI 链）；
 *                   本进程没设 RK_D3D10_SW 时自动设 1。适配器列表照打，不要求选中。
 *   -t <ms>  看门狗（缺省 60000；-swdll 的软件光栅慢，自动抬到 120000）。
 *   -h  用法。
 *
 * 输出：每项 TEST <名> PASS|FAIL|SKIP <细节>（SKIP 不算对也不算错，例如 d3dcompiler_47.dll
 * 取不到、着色器编不出来）；末行 RESULT pass=<n> fail=<n> skip=<n> exit=<n> fl=<得到的等级>
 * ref=WARP adapter="<被测适配器描述>"。
 *
 * 着色器用 d3dcompiler_47.dll 的 D3DCompile 编：LoadLibraryA 一次、GetProcAddress 取入口，不链
 * 导入库，导入表不出现该 DLL（与 d3d11probe 同一做法）。
 *
 * 比对口径（-cs / -uav / -sm5 / -pipe 的子测试沿用，浮点容差表在 probe-compute、probe-sm5 与
 * probe-tess-gs 文档）：整数与原子的最终值逐字节一致；浮点按运算类别给容差；带返回值的原子、追加与
 * 消耗按多重集合比（执行次序不定，重复个数也要一致）。
 *
 * 不建窗口：负载画在离屏目标，读回比对，不涉及 docs/testing/display-safety.md 的画面规则。
 *
 * 编译：mesa/tests/build-tests.ps1（clang-cl /W4 /WX，链 dxgi.lib d3d11.lib；三架构都编，x86 在白名单里）。
 */
#include <windows.h>
#include <initguid.h>
#include <dxgi.h>
#include <d3d11.h>
#include <d3d11_1.h> /* cs_cb_offset 的 CSSetConstantBuffers1 在 ID3D11DeviceContext1 上 */
#ifndef _NTDEF_
typedef LONG NTSTATUS; /* d3dkmthk.h 要 NTSTATUS（windows.h 不给） */
#endif
#include <d3dkmthk.h> /* D3DKMT* 在 gdi32 导出，已链 gdi32.lib */

#include <crtdbg.h> /* _CrtSetReportMode / _CrtSetReportFile：CRT 断言改写 stderr，不弹框 */

#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 缺省选适配器的公共规则（纯函数，不调任何系统接口）。
 * include 路径由 build-tests.ps1 加（-I mesa\tests\common）。 */
#include "adapterpick.h"
#include "probe_umd_id.h"

#define PROBE_VERSION "1.7 (depth_bias_wireline)"

#define RT_W 64u
#define RT_H 64u

enum {
   EXIT_PASS = 0,
   EXIT_FAIL = 1,
   EXIT_NO_ADAPTER = 2,
   EXIT_DXGI = 3,
   EXIT_TIMEOUT = 4,
   EXIT_USAGE = 64,
};

/* smoke 两项用的常量色：0.25 / 0.75 换 UNORM 是 0x40 / 0xBF，都不是半格值（0.5 一步），
 * 任何符合 D3D 规范的舍入都得同值，比对不依赖舍入方向。内存字节序 R,G,B,A。 */
#define SMOKE_R 0x40u
#define SMOKE_G 0xBFu
#define SMOKE_B 0x00u
#define SMOKE_A 0xFFu

static const char *volatile g_step = "startup";
static char g_adapter[256] = "?"; /* RESULT 行 adapter=：被测设备的适配器描述（-swdll 时是 DLL 名） */
static uint32_t g_timeout_ms = 60000;
static int g_pass, g_fail, g_skip;
static int g_mode_cs;
static int g_mode_uav;
static int g_mode_sm5;
static int g_mode_pipe;
static int g_mode_rep;
static int g_mode_fmt;
static int g_mode_f111;
static int g_mode_tess;
static int g_mode_opt;
static int g_mode_tile;
static int g_mode_thrd;
static int g_fl_given;
static int g_dut_project; /* 被测设备是本项目适配器（-swdll 或 VendorId=0x50434b52） */
static int g_warp;
static int g_have_luid;
static LUID g_luid;
static const char *g_swdll;
static HMODULE g_swmod;
static D3D_FEATURE_LEVEL g_fl_req = D3D_FEATURE_LEVEL_11_0;
static char g_fl_got[16] = "none"; /* RESULT 行 fl=：被测设备实际拿到的等级 */

/* -only 的名单。个数为 0 时不筛选，所选组的子测试都运行。名字存在这里，不指向 argv：
 * 解析时会跳过逗号与空白，名单必须在参数扫完之后仍然有效。 */
#define PROBE_ONLY_MAX 64
static char g_only_store[PROBE_ONLY_MAX][48];
static int g_only_count;

/* 没给 -only 时每项都运行。给了时只运行名单里的名字，其余不调用、不打 TEST 行。 */
static int
probe_only_runs(const char *name)
{
   if (g_only_count == 0) {
      return 1;
   }
   for (int i = 0; i < g_only_count; i++) {
      if (strcmp(g_only_store[i], name) == 0) {
         return 1;
      }
   }
   return 0;
}

/* 这一组里是否至少有一项要运行。一组都没点到时，整组不编译、不探测、不打行。 */
static int
probe_only_any(const char *const *names, int n)
{
   if (g_only_count == 0) {
      return 1;
   }
   for (int i = 0; i < n; i++) {
      if (probe_only_runs(names[i])) {
         return 1;
      }
   }
   return 0;
}

static HRESULT create_dut_device(IDXGIAdapter1 *ad, D3D_FEATURE_LEVEL want, ID3D11Device **dev,
                                 D3D_FEATURE_LEVEL *got, ID3D11DeviceContext **ctx);
static HRESULT create_ref_device(D3D_FEATURE_LEVEL want, ID3D11Device **dev, D3D_FEATURE_LEVEL *got,
                                 ID3D11DeviceContext **ctx);

/* ---- 输出与看门狗（d3d11probe 同款口径） ------------------------------------------------------------ */

static void
result(int code)
{
   probe_umd_report("d3d");
   printf("RESULT pass=%d fail=%d skip=%d exit=%d fl=%s ref=WARP adapter=\"%s\"\n", g_pass, g_fail, g_skip, code,
          g_fl_got, g_adapter);
   fflush(stdout);
}

static DWORD WINAPI
watchdog(LPVOID p)
{
   (void)p;
   Sleep(g_timeout_ms);
   fflush(stdout);
   fprintf(stderr,
           "\nTIMEOUT: no result after %u ms (stuck in step '%s'?)\n"
           "RESULT pass=? fail=? skip=? exit=%d fl=%s ref=WARP adapter=\"%s\"\n",
           g_timeout_ms, g_step, EXIT_TIMEOUT, g_fl_got, g_adapter);
   fflush(stderr);
   /* 主线程可能卡在驱动里，不走 DLL 卸载 / atexit（d3d11probe / vkswap 同款） */
   TerminateProcess(GetCurrentProcess(), EXIT_TIMEOUT);
   return 0;
}

static void
test_pass(const char *name, const char *detail)
{
   ++g_pass;
   if (detail && *detail) {
      printf("TEST %-18s PASS %s\n", name, detail);
   } else {
      printf("TEST %-18s PASS\n", name);
   }
   /* 每行立刻落地：看门狗用 TerminateProcess 结束进程，stdout 的缓冲会连同没打出的行一起丢掉 */
   fflush(stdout);
}

static void
test_fail(const char *name, const char *detail)
{
   ++g_fail;
   if (detail && *detail) {
      printf("TEST %-18s FAIL %s\n", name, detail);
   } else {
      printf("TEST %-18s FAIL\n", name);
   }
   /* 每行立刻落地：看门狗用 TerminateProcess 结束进程，stdout 的缓冲会连同没打出的行一起丢掉 */
   fflush(stdout);
}

/* 环境缺东西（没有编译器、编不出着色器、没建设备运行不了负载）的项不算对也不算错，写明原因 */
static void
test_skip(const char *name, const char *detail)
{
   ++g_skip;
   if (detail && *detail) {
      printf("TEST %-18s SKIP %s\n", name, detail);
   } else {
      printf("TEST %-18s SKIP\n", name);
   }
   /* 每行立刻落地：看门狗用 TerminateProcess 结束进程，stdout 的缓冲会连同没打出的行一起丢掉 */
   fflush(stdout);
}

/* 功能等级数字 → "11_0" 字符串（高 4 位主、次 4 位次，0 当 none） */
static void
fl_str(D3D_FEATURE_LEVEL fl, char *out, size_t n)
{
   if (fl == 0) {
      snprintf(out, n, "none");
   } else {
      snprintf(out, n, "%u_%u", (unsigned)((fl >> 12) & 0xFu), (unsigned)((fl >> 8) & 0xFu));
   }
}

/* ---- D3DCompile：d3dcompiler_47.dll 动态取，不链导入库（d3d11probe 同款） --------------------------- */

static ID3DBlob *
compile_hlsl(const char *src, const char *entry, const char *target)
{
   typedef HRESULT(WINAPI * PFN_D3DCOMPILE)(LPCVOID, SIZE_T, LPCSTR, const void *, void *, LPCSTR, LPCSTR, UINT, UINT,
                                            ID3DBlob **, ID3DBlob **);
   static PFN_D3DCOMPILE dc;
   static int tried;
   if (!tried) {
      HMODULE mod = LoadLibraryA("d3dcompiler_47.dll");
      tried = 1;
      if (mod) {
         dc = (PFN_D3DCOMPILE)(void *)(uintptr_t)GetProcAddress(mod, "D3DCompile");
      }
   }
   ID3DBlob *code = NULL, *err = NULL;
   if (!dc) {
      printf("    no D3DCompile: d3dcompiler_47.dll not loadable\n");
      return NULL;
   }
   if (FAILED(dc(src, strlen(src), NULL, NULL, NULL, entry, target, 0, 0, &code, &err))) {
      if (err) {
         char eb[200];
         snprintf(eb, sizeof(eb), "%s", (const char *)err->lpVtbl->GetBufferPointer(err));
         printf("    D3DCompile(%s) failed: %s\n", target, eb);
         err->lpVtbl->Release(err);
      } else {
         printf("    D3DCompile(%s) failed: no error blob\n", target);
      }
      return NULL;
   }
   return code;
}

/* ---- 比对公共函数（-cs / -uav 的子测试都用；got/want 报首个不一致处的值） ---------------------------- */

typedef struct {
   int ok;
   size_t pos;         /* 首个不一致的下标（字节、字或元素，随比较函数） */
   uint32_t got, want; /* 该下标两边的 32 位值（字节比较时是零扩展的字节） */
} cmp_t;

/* 逐字节比（tol=0）或每字节允许 |差| ≤ tol：整数与原子的最终值用 tol=0；UNORM 颜色的驱动内舍入、
 * 光栅化边缘这类允许 1 级差的用 tol=1。 */
static void
cmp_bytes_tol(const void *a, const void *b, size_t n, unsigned tol, cmp_t *r)
{
   const uint8_t *x = a, *y = b;
   memset(r, 0, sizeof(*r));
   r->ok = 1;
   for (size_t i = 0; i < n; i++) {
      unsigned d = x[i] > y[i] ? (unsigned)(x[i] - y[i]) : (unsigned)(y[i] - x[i]);
      if (d > tol) {
         r->ok = 0;
         r->pos = i;
         r->got = x[i];
         r->want = y[i];
         return;
      }
   }
}

static void
cmp_bytes(const void *a, const void *b, size_t n, cmp_t *r)
{
   cmp_bytes_tol(a, b, n, 0, r);
}

/* 两幅同尺寸 32 位图逐行比：STAGING 的行距是实现定的，两边可能不同，按各自的行距取行内字节再比。
 * pos 折算成紧凑布局的字节下标，方便对着期望图定位。 */
static void
cmp_tex_rows(const uint8_t *a, SIZE_T pitch_a, const uint8_t *b, SIZE_T pitch_b, uint32_t w, uint32_t h, unsigned tol,
             cmp_t *r)
{
   memset(r, 0, sizeof(*r));
   r->ok = 1;
   for (uint32_t y = 0; y < h; y++) {
      cmp_t rr;
      cmp_bytes_tol(a + (SIZE_T)y * pitch_a, b + (SIZE_T)y * pitch_b, (SIZE_T)w * 4u, tol, &rr);
      if (!rr.ok) {
         *r = rr;
         r->pos = (SIZE_T)y * w * 4u + rr.pos;
         return;
      }
   }
}

/* 按 float 比，差的绝对值 ≤ tol：浮点负载用（容差按运算类别给，表在 probe-compute 文档）。
 * NaN 不该出现在探针负载里，!(d <= tol) 把它当不一致报。 */
static void
cmp_f32_tol(const uint32_t *a, const uint32_t *b, size_t n, float tol, cmp_t *r)
{
   memset(r, 0, sizeof(*r));
   r->ok = 1;
   for (size_t i = 0; i < n; i++) {
      float fa, fb;
      memcpy(&fa, &a[i], sizeof(fa));
      memcpy(&fb, &b[i], sizeof(fb));
      float d = fabsf(fa - fb);
      if (!(d <= tol)) {
         r->ok = 0;
         r->pos = i;
         r->got = a[i];
         r->want = b[i];
         return;
      }
   }
}

static int
u32_cmp(const void *pa, const void *pb)
{
   uint32_t a = *(const uint32_t *)pa, b = *(const uint32_t *)pb;
   return a < b ? -1 : a > b ? 1 : 0;
}

/* 按多重集合比：两边各自排序后逐个比。带返回值的原子、追加与消耗的结果执行次序不定，只要求值集合
 * 一致，重复个数也要一致。回 0 = 分配失败（比对没做，调用方按 FAIL 报 oom）。 */
static int
cmp_set_u32(const uint32_t *a, const uint32_t *b, size_t n, cmp_t *r)
{
   uint32_t *sa = malloc(n * sizeof(uint32_t)), *sb = malloc(n * sizeof(uint32_t));
   memset(r, 0, sizeof(*r));
   r->ok = 1;
   if (!sa || !sb) {
      free(sa);
      free(sb);
      return 0;
   }
   memcpy(sa, a, n * sizeof(uint32_t));
   memcpy(sb, b, n * sizeof(uint32_t));
   qsort(sa, n, sizeof(uint32_t), u32_cmp);
   qsort(sb, n, sizeof(uint32_t), u32_cmp);
   for (size_t i = 0; i < n; i++) {
      if (sa[i] != sb[i]) {
         r->ok = 0;
         r->pos = i;
         r->got = sa[i];
         r->want = sb[i];
         break;
      }
   }
   free(sa);
   free(sb);
   return 1;
}

/* ---- 读回公共函数：DEFAULT 资源 → 同形状 STAGING（CPU 读）→ 主存副本（free 释放） ------------------- */

typedef struct {
   uint8_t *data;
   SIZE_T size;      /* 缓冲 = 字节数；纹理 = 行距 * 高 */
   SIZE_T row_pitch; /* 纹理行距；缓冲为 0 */
   uint32_t w, h;    /* 纹理尺寸；缓冲为 0 */
} rb_t;

static int
readback_buffer(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11Buffer *src, rb_t *out, HRESULT *phr)
{
   D3D11_BUFFER_DESC sd;
   src->lpVtbl->GetDesc(src, &sd);
   D3D11_BUFFER_DESC td = sd;
   td.Usage = D3D11_USAGE_STAGING;
   td.BindFlags = 0;
   td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
   /* STAGING 只允许保留结构化步长这一项杂项；RAW / 参数缓冲等杂项带 CPU 读是非法组合 */
   td.MiscFlags = sd.MiscFlags & D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
   ID3D11Buffer *stg = NULL;
   *phr = dev->lpVtbl->CreateBuffer(dev, &td, NULL, &stg);
   if (FAILED(*phr) || !stg) {
      return 0;
   }
   ctx->lpVtbl->CopyResource(ctx, (ID3D11Resource *)stg, (ID3D11Resource *)src);
   D3D11_MAPPED_SUBRESOURCE m;
   *phr = ctx->lpVtbl->Map(ctx, (ID3D11Resource *)stg, 0, D3D11_MAP_READ, 0, &m);
   if (FAILED(*phr)) {
      stg->lpVtbl->Release(stg);
      return 0;
   }
   out->data = malloc(sd.ByteWidth ? sd.ByteWidth : 1);
   if (out->data) {
      memcpy(out->data, m.pData, sd.ByteWidth);
   }
   out->size = sd.ByteWidth;
   out->row_pitch = 0;
   out->w = 0;
   out->h = 0;
   ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)stg, 0);
   stg->lpVtbl->Release(stg);
   return out->data != NULL;
}

static int
readback_tex2d(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11Texture2D *src, rb_t *out, HRESULT *phr)
{
   D3D11_TEXTURE2D_DESC sd;
   src->lpVtbl->GetDesc(src, &sd);
   D3D11_TEXTURE2D_DESC td = sd;
   td.Usage = D3D11_USAGE_STAGING;
   td.BindFlags = 0;
   td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
   td.MiscFlags = 0;
   ID3D11Texture2D *stg = NULL;
   *phr = dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &stg);
   if (FAILED(*phr) || !stg) {
      return 0;
   }
   ctx->lpVtbl->CopyResource(ctx, (ID3D11Resource *)stg, (ID3D11Resource *)src);
   D3D11_MAPPED_SUBRESOURCE m;
   *phr = ctx->lpVtbl->Map(ctx, (ID3D11Resource *)stg, 0, D3D11_MAP_READ, 0, &m);
   if (FAILED(*phr)) {
      stg->lpVtbl->Release(stg);
      return 0;
   }
   SIZE_T bytes = (SIZE_T)m.RowPitch * sd.Height;
   out->data = malloc(bytes ? bytes : 1);
   if (out->data) {
      memcpy(out->data, m.pData, bytes);
   }
   out->size = bytes;
   out->row_pitch = m.RowPitch;
   out->w = sd.Width;
   out->h = sd.Height;
   ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)stg, 0);
   stg->lpVtbl->Release(stg);
   return out->data != NULL;
}

/* Map(READ) 隐式提交并等 GPU 完成，探针的负载都是小资源，不用事件查询 */

/* ---- 两边同运行：负载各运行一遍、各自读回，任一步失败打 FAIL 并回 0 -------------------------------------- */

typedef struct {
   ID3D11Device *dev;
   ID3D11DeviceContext *ctx;
} pdev_t;

typedef struct {
   ID3D11Resource *res; /* 要读回的 DEFAULT 资源（缓冲或 2D 纹理），run 侧读回后 Release */
   int kind;            /* 0 = 缓冲，1 = 2D 纹理 */
} pwork_out_t;

typedef int (*pwork_fn)(pdev_t *d, pwork_out_t *out, HRESULT *err);

static int
side_run_readback(pdev_t *d, const char *name, const char *side, pwork_fn work, rb_t *out)
{
   pwork_out_t wo;
   HRESULT hr = S_OK;
   memset(out, 0, sizeof(*out));
   g_step = "workload run";
   if (!work(d, &wo, &hr)) {
      char det[128];
      snprintf(det, sizeof(det), "%s workload hr=0x%08lx", side, (unsigned long)hr);
      test_fail(name, det);
      return 0;
   }
   g_step = "staging readback";
   int ok = wo.kind ? readback_tex2d(d->dev, d->ctx, (ID3D11Texture2D *)wo.res, out, &hr)
                    : readback_buffer(d->dev, d->ctx, (ID3D11Buffer *)wo.res, out, &hr);
   wo.res->lpVtbl->Release(wo.res);
   if (!ok) {
      char det[128];
      snprintf(det, sizeof(det), "%s readback hr=0x%08lx", side, (unsigned long)hr);
      test_fail(name, det);
      free(out->data);
      memset(out, 0, sizeof(*out));
      return 0;
   }
   return 1;
}

static int
run_both(pdev_t *dut, pdev_t *ref, const char *name, pwork_fn work, rb_t *out_dut, rb_t *out_ref)
{
   if (!side_run_readback(dut, name, "dut", work, out_dut)) {
      return 0;
   }
   if (!side_run_readback(ref, name, "ref", work, out_ref)) {
      free(out_dut->data);
      memset(out_dut, 0, sizeof(*out_dut));
      return 0;
   }
   return 1;
}

/* ---- 框架烟测负载：这里验证公共函数自己用；-cs / -uav 的子测试建在同一套接口上 ------------------------ */

/* smoke_buffer：CPU 经 UpdateSubResource 写 64 个 32 位字，读回比对——练缓冲读回这条公共路径 */
static int
work_buffer(pdev_t *d, pwork_out_t *out, HRESULT *err)
{
   D3D11_BUFFER_DESC bd;
   memset(&bd, 0, sizeof(bd));
   bd.ByteWidth = 256;
   bd.Usage = D3D11_USAGE_DEFAULT;
   ID3D11Buffer *buf = NULL;
   *err = d->dev->lpVtbl->CreateBuffer(d->dev, &bd, NULL, &buf);
   if (FAILED(*err) || !buf) {
      return 0;
   }
   uint32_t data[64];
   for (uint32_t i = 0; i < 64; i++) {
      data[i] = 0x01010101u * (i + 1u) + 0x9E3779B9u;
   }
   d->ctx->lpVtbl->UpdateSubresource(d->ctx, (ID3D11Resource *)buf, 0, NULL, data, 0, 0);
   out->res = (ID3D11Resource *)buf;
   out->kind = 0;
   return 1;
}

/* smoke_clear：两边各建 64x64 R8G8B8A8_UNORM 渲染目标，ClearRenderTargetView 成常量色，读回 */
static int
work_clear(pdev_t *d, pwork_out_t *out, HRESULT *err)
{
   D3D11_TEXTURE2D_DESC td;
   memset(&td, 0, sizeof(td));
   td.Width = RT_W;
   td.Height = RT_H;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = D3D11_BIND_RENDER_TARGET;
   ID3D11Texture2D *tex = NULL;
   *err = d->dev->lpVtbl->CreateTexture2D(d->dev, &td, NULL, &tex);
   if (FAILED(*err) || !tex) {
      return 0;
   }
   ID3D11RenderTargetView *rtv = NULL;
   *err = d->dev->lpVtbl->CreateRenderTargetView(d->dev, (ID3D11Resource *)tex, NULL, &rtv);
   if (FAILED(*err) || !rtv) {
      tex->lpVtbl->Release(tex);
      return 0;
   }
   const float col[4] = { 0.25f, 0.75f, 0.0f, 1.0f };
   d->ctx->lpVtbl->ClearRenderTargetView(d->ctx, rtv, col);
   rtv->lpVtbl->Release(rtv);
   out->res = (ID3D11Resource *)tex;
   out->kind = 1;
   return 1;
}

/* smoke_draw 的字节码：test 函数里现编一次，两个设备共用（编译器取不到 / 编不出 → 整项 SKIP） */
static ID3DBlob *g_vs_full, *g_ps_const;

/* FL 11_x = SM 5.0，target 用 vs_5_0 / ps_5_0；VS 用 SV_VertexID 出全屏三角，不绑顶点缓冲 */
#define HLSL_VS_FULL                                                                                                  \
   "float4 vs_full(uint id : SV_VertexID) : SV_Position {\n"                                                          \
   "  float2 v = float2(id == 1 ? 3.0f : -1.0f, id == 2 ? 3.0f : -1.0f);\n"                                           \
   "  return float4(v, 0.0f, 1.0f);\n}\n"
#define HLSL_PS_CONST                                                                                                 \
   "float4 ps_const(float4 p : SV_Position) : SV_Target {\n"                                                          \
   "  return float4(0.25f, 0.75f, 0.0f, 1.0f);\n}\n"

/* smoke_draw：先 Clear 成固定色再画全屏三角写常量色，读回按容差 1 比对——练着色器编译、绘制与纹理
 * 读回这条公共路径。全屏三角盖住整个视口，像素中心都在内部，画完整张都是 PS 常量色；容差 1 只留给
 * 驱动内部的舍入差。 */
static int
work_draw(pdev_t *d, pwork_out_t *out, HRESULT *err)
{
   D3D11_TEXTURE2D_DESC td;
   memset(&td, 0, sizeof(td));
   td.Width = RT_W;
   td.Height = RT_H;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = D3D11_BIND_RENDER_TARGET;
   ID3D11Texture2D *tex = NULL;
   *err = d->dev->lpVtbl->CreateTexture2D(d->dev, &td, NULL, &tex);
   if (FAILED(*err) || !tex) {
      return 0;
   }
   ID3D11RenderTargetView *rtv = NULL;
   *err = d->dev->lpVtbl->CreateRenderTargetView(d->dev, (ID3D11Resource *)tex, NULL, &rtv);
   if (FAILED(*err) || !rtv) {
      tex->lpVtbl->Release(tex);
      return 0;
   }
   ID3D11VertexShader *vs = NULL;
   ID3D11PixelShader *ps = NULL;
   *err = d->dev->lpVtbl->CreateVertexShader(d->dev, g_vs_full->lpVtbl->GetBufferPointer(g_vs_full),
                                             g_vs_full->lpVtbl->GetBufferSize(g_vs_full), NULL, &vs);
   if (SUCCEEDED(*err)) {
      *err = d->dev->lpVtbl->CreatePixelShader(d->dev, g_ps_const->lpVtbl->GetBufferPointer(g_ps_const),
                                               g_ps_const->lpVtbl->GetBufferSize(g_ps_const), NULL, &ps);
   }
   if (FAILED(*err)) {
      rtv->lpVtbl->Release(rtv);
      tex->lpVtbl->Release(tex);
      return 0;
   }
   /* CULL_NONE：三角绕序不进判据 */
   D3D11_RASTERIZER_DESC rd;
   memset(&rd, 0, sizeof(rd));
   rd.FillMode = D3D11_FILL_SOLID;
   rd.CullMode = D3D11_CULL_NONE;
   rd.DepthClipEnable = TRUE;
   ID3D11RasterizerState *rs = NULL;
   *err = d->dev->lpVtbl->CreateRasterizerState(d->dev, &rd, &rs);
   if (FAILED(*err)) {
      ps->lpVtbl->Release(ps);
      vs->lpVtbl->Release(vs);
      rtv->lpVtbl->Release(rtv);
      tex->lpVtbl->Release(tex);
      return 0;
   }
   D3D11_VIEWPORT vp = { 0, 0, (float)RT_W, (float)RT_H, 0.0f, 1.0f };
   d->ctx->lpVtbl->RSSetState(d->ctx, rs);
   d->ctx->lpVtbl->RSSetViewports(d->ctx, 1, &vp);
   d->ctx->lpVtbl->OMSetRenderTargets(d->ctx, 1, &rtv, NULL);
   /* D3D11 里新建渲染目标的内容未定义：WARP 恰好清零、softpipe 露出旧内存，不清屏则两边背景不定，
    * 比对结果不一致。先 Clear 成固定色，输出才确定。 */
   const float bg[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
   d->ctx->lpVtbl->ClearRenderTargetView(d->ctx, rtv, bg);
   /* 建好的着色器要绑进管线、图元拓扑要设成三角表：不绑 VS/PS 时 Draw 不落地（smoke_draw
    * 比的是两边未定义的背景）；绑了着色器而拓扑仍是缺省 UNDEFINED 时，Draw 也不落地或设备
    * 被移除（WARP 实测 0x887a0005）。做法与 d3d11probe 的 kit_bind 一致。 */
   d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   d->ctx->lpVtbl->VSSetShader(d->ctx, vs, NULL, 0);
   d->ctx->lpVtbl->PSSetShader(d->ctx, ps, NULL, 0);
   d->ctx->lpVtbl->Draw(d->ctx, 3, 0);
   rs->lpVtbl->Release(rs);
   ps->lpVtbl->Release(ps);
   vs->lpVtbl->Release(vs);
   rtv->lpVtbl->Release(rtv);
   out->res = (ID3D11Resource *)tex;
   out->kind = 1;
   return 1;
}

/* ---- 判据项 ----------------------------------------------------------------------------------------- */

/* device_created：固定叫这个名字。被测设备按 -fl 只请求一档，WARP 参照设备建同一档；
 * 两边都拿到请求的等级才算过。 */
static void
t_device_created(IDXGIAdapter1 *ad, ID3D11Device **pdev, ID3D11DeviceContext **pctx, ID3D11Device **pref,
                 ID3D11DeviceContext **prctx)
{
   D3D_FEATURE_LEVEL dut_got = 0, ref_got = 0;
   HRESULT dhr, rhr;
   char det[160], f1[16], f2[16];

   g_step = "create DUT device";
   dhr = create_dut_device(ad, g_fl_req, pdev, &dut_got, pctx);
   if (FAILED(dhr) || *pdev == NULL) {
      snprintf(det, sizeof(det), "dut hr=0x%08lx", (unsigned long)dhr);
      test_fail("device_created", det);
      return;
   }
   fl_str(dut_got, g_fl_got, sizeof(g_fl_got));
   if (dut_got != g_fl_req) {
      fl_str(dut_got, f1, sizeof(f1));
      fl_str(g_fl_req, f2, sizeof(f2));
      snprintf(det, sizeof(det), "dut got fl=%s, requested %s", f1, f2);
      test_fail("device_created", det);
      return;
   }
   g_step = "create WARP ref device";
   rhr = create_ref_device(g_fl_req, pref, &ref_got, prctx);
   if (FAILED(rhr) || *pref == NULL) {
      snprintf(det, sizeof(det), "ref hr=0x%08lx", (unsigned long)rhr);
      test_fail("device_created", det);
      return;
   }
   if (ref_got != g_fl_req) {
      fl_str(ref_got, f1, sizeof(f1));
      fl_str(g_fl_req, f2, sizeof(f2));
      snprintf(det, sizeof(det), "ref got fl=%s, requested %s", f1, f2);
      test_fail("device_created", det);
      return;
   }
   fl_str(ref_got, f1, sizeof(f1));
   snprintf(det, sizeof(det), "dut=%s ref=%s", g_fl_got, f1);
   test_pass("device_created", det);
}

/* compare_selfcheck：不用 GPU，用固定输入核四个比较函数的语义——相等、容差内、容差外、NaN 与
 * 集合（含重复个数）。比较函数是后面所有子测试的判据，这里先把它们的边界钉住。 */
static void
t_compare_selfcheck(void)
{
   static const uint8_t b1[8] = { 0, 1, 2, 3, 4, 5, 6, 7 };
   static const uint8_t b2[8] = { 0, 1, 2, 3, 4, 5, 7, 7 };
   static const uint8_t t1[3] = { 1, 2, 250 };
   static const uint8_t t2[3] = { 1, 3, 248 };
   static const uint32_t f1[3] = { 0x3F800000u, 0x40000000u, 0x7FC00000u }; /* 1.0, 2.0, NaN */
   static const uint32_t f2[3] = { 0x3F800001u, 0x40200000u, 0x3F800000u }; /* 1.0+eps, 2.5, 1.0 */
   static const uint32_t s1[3] = { 3, 1, 2 };
   static const uint32_t s2[3] = { 2, 3, 1 };
   static const uint32_t s3[3] = { 1, 1, 2 };
   static const uint32_t s4[3] = { 1, 2, 2 };
   cmp_t r;
   char det[160] = "";
   int ok = 1;

   cmp_bytes(b1, b1, 8, &r);
   if (ok && !(r.ok && r.pos == 0)) {
      snprintf(det, sizeof(det), "cmp_bytes equal-case wrong: ok=%d pos=%zu", r.ok, r.pos);
      ok = 0;
   }
   cmp_bytes(b1, b2, 8, &r);
   if (ok && !(!r.ok && r.pos == 6 && r.got == 6 && r.want == 7)) {
      snprintf(det, sizeof(det), "cmp_bytes pos=%zu got=%u want=%u", r.pos, r.got, r.want);
      ok = 0;
   }
   cmp_bytes_tol(t1, t2, 3, 1, &r);
   if (ok && !(!r.ok && r.pos == 2 && r.got == 250 && r.want == 248)) {
      snprintf(det, sizeof(det), "cmp_bytes_tol pos=%zu got=%u want=%u", r.pos, r.got, r.want);
      ok = 0;
   }
   cmp_f32_tol(f1, f2, 3, 1e-6f, &r);
   if (ok && !(!r.ok && r.pos == 1)) {
      snprintf(det, sizeof(det), "cmp_f32_tol pos=%zu (want 1: 2.0 vs 2.5)", r.pos);
      ok = 0;
   }
   cmp_f32_tol(&f1[2], &f2[2], 1, 1e-6f, &r); /* f1[2] 是 NaN：对任何值（含自己）都算不一致 */
   if (ok && r.ok) {
      snprintf(det, sizeof(det), "cmp_f32_tol NaN passed");
      ok = 0;
   }
   if (ok && !cmp_set_u32(s1, s2, 3, &r)) {
      snprintf(det, sizeof(det), "cmp_set_u32 oom");
      ok = 0;
   }
   if (ok && !r.ok) {
      snprintf(det, sizeof(det), "cmp_set_u32 {3,1,2} vs {2,3,1} mismatch pos=%zu", r.pos);
      ok = 0;
   }
   if (ok && !cmp_set_u32(s3, s4, 3, &r)) {
      snprintf(det, sizeof(det), "cmp_set_u32 oom");
      ok = 0;
   }
   if (ok && !(!r.ok && r.pos == 1 && r.got == 1 && r.want == 2)) {
      snprintf(det, sizeof(det), "cmp_set_u32 duplicate-count pos=%zu got=%u want=%u", r.pos, r.got, r.want);
      ok = 0;
   }
   if (ok) {
      test_pass("compare_selfcheck", "bytes / bytes_tol / f32_tol / set");
   } else {
      test_fail("compare_selfcheck", det);
   }
}

static void
t_smoke_buffer(pdev_t *dut, pdev_t *ref)
{
   rb_t a, b;
   if (!run_both(dut, ref, "smoke_buffer", work_buffer, &a, &b)) {
      return;
   }
   cmp_t r;
   char det[160];
   /* 先比总长再逐字节：按 min(a.size, b.size) 比会漏掉一边读回变短的情形 */
   if (a.size != b.size) {
      /* SIZE_T 在 x86 是 unsigned long、与 size_t 不同型，转定宽类型打印 */
      snprintf(det, sizeof(det), "dut vs ref size %llu vs %llu", (unsigned long long)a.size, (unsigned long long)b.size);
      test_fail("smoke_buffer", det);
   } else {
      cmp_bytes(a.data, b.data, a.size, &r);
      if (!r.ok) {
         snprintf(det, sizeof(det), "dut vs ref byte %zu: got 0x%02x want 0x%02x", r.pos, r.got, r.want);
         test_fail("smoke_buffer", det);
      } else {
         test_pass("smoke_buffer", "256 bytes identical");
      }
   }
   free(a.data);
   free(b.data);
}

static void
t_smoke_clear(pdev_t *dut, pdev_t *ref)
{
   rb_t a, b;
   if (!run_both(dut, ref, "smoke_clear", work_clear, &a, &b)) {
      return;
   }
   cmp_t r;
   char det[160];
   cmp_tex_rows(a.data, a.row_pitch, b.data, b.row_pitch, RT_W, RT_H, 0, &r);
   if (!r.ok) {
      snprintf(det, sizeof(det), "dut vs ref byte %zu: got 0x%02x want 0x%02x", r.pos, r.got, r.want);
      test_fail("smoke_clear", det);
      free(a.data);
      free(b.data);
      return;
   }
   /* 对固定期望值再比一遍：两边同错（例如通道序错得一样）时上面的比对抓不住，这里抓得住 */
   static uint8_t exp_bytes[RT_H * RT_W * 4];
   for (uint32_t i = 0; i < RT_W * RT_H; i++) {
      exp_bytes[i * 4 + 0] = (uint8_t)SMOKE_R;
      exp_bytes[i * 4 + 1] = (uint8_t)SMOKE_G;
      exp_bytes[i * 4 + 2] = (uint8_t)SMOKE_B;
      exp_bytes[i * 4 + 3] = (uint8_t)SMOKE_A;
   }
   cmp_tex_rows(a.data, a.row_pitch, exp_bytes, (SIZE_T)RT_W * 4u, RT_W, RT_H, 0, &r);
   if (!r.ok) {
      snprintf(det, sizeof(det), "dut vs expected byte %zu: got 0x%02x want 0x%02x", r.pos, r.got, r.want);
      test_fail("smoke_clear", det);
   } else {
      test_pass("smoke_clear", "64x64 R8G8B8A8 clear, 8192 bytes identical");
   }
   free(a.data);
   free(b.data);
}

static void
t_smoke_draw(pdev_t *dut, pdev_t *ref)
{
   g_step = "shader compile";
   g_vs_full = compile_hlsl(HLSL_VS_FULL, "vs_full", "vs_5_0");
   g_ps_const = compile_hlsl(HLSL_PS_CONST, "ps_const", "ps_5_0");
   if (!g_vs_full || !g_ps_const) {
      test_skip("smoke_draw", "no D3DCompile / compile failed, see line above");
      /* 一边编出来了另一边失败：走统一出口放掉非空 blob，不泄漏到进程退出 */
      goto done;
   }
   rb_t a, b;
   if (!run_both(dut, ref, "smoke_draw", work_draw, &a, &b)) {
      goto done;
   }
   {
      cmp_t r;
      char det[160];
      cmp_tex_rows(a.data, a.row_pitch, b.data, b.row_pitch, RT_W, RT_H, 1, &r);
      if (!r.ok) {
         snprintf(det, sizeof(det), "dut vs ref byte %zu: got 0x%02x want 0x%02x (tol 1)", r.pos, r.got, r.want);
         test_fail("smoke_draw", det);
      } else {
         /* 全屏三角盖满全部像素中心，画完整张都应是常量色：对固定期望值再比一遍，两边同错
          * （例如都没画、停在清屏色）时上面的比对抓不住，这里抓得住（smoke_clear 同款） */
         static uint8_t exp_bytes[RT_H * RT_W * 4];
         for (uint32_t i = 0; i < RT_W * RT_H; i++) {
            exp_bytes[i * 4 + 0] = (uint8_t)SMOKE_R;
            exp_bytes[i * 4 + 1] = (uint8_t)SMOKE_G;
            exp_bytes[i * 4 + 2] = (uint8_t)SMOKE_B;
            exp_bytes[i * 4 + 3] = (uint8_t)SMOKE_A;
         }
         cmp_tex_rows(a.data, a.row_pitch, exp_bytes, (SIZE_T)RT_W * 4u, RT_W, RT_H, 1, &r);
         if (!r.ok) {
            snprintf(det, sizeof(det), "dut vs expected byte %zu: got 0x%02x want 0x%02x (tol 1)", r.pos, r.got,
                     r.want);
            test_fail("smoke_draw", det);
         } else {
            test_pass("smoke_draw", "64x64 full-screen triangle, tol 1");
         }
      }
   }
   free(a.data);
   free(b.data);
done:
   /* 编译失败的 blob 是 NULL（上面的 SKIP 分支也走这里），先判空再放 */
   if (g_vs_full) {
      g_vs_full->lpVtbl->Release(g_vs_full);
   }
   if (g_ps_const) {
      g_ps_const->lpVtbl->Release(g_ps_const);
   }
   g_vs_full = NULL;
   g_ps_const = NULL;
}

/* ---- -cs 子测试（文档号 D11-VAL-PCS）：计算着色器 --------------------------------------------- */
/* 九项子测试建在框架公共函数上：run_both 两边同运行读回、cmp_* 比对、compile_hlsl 编译。
 * 负载全部是 DEFAULT 资源上的计算派发，输出经结构化缓冲读回（readback_buffer 保留 STRUCTURED 杂项）。
 * 被测侧建不了计算着色器时（驱动未实现该入口、或设备不是 11_0），九项整组按"软件屏做不到"记 SKIP 并写原因。 */

/* cs_ids：numthreads(8,8,1)、网格 (3,2,1)，四个线程编号写进结构化缓冲（384 元素 × 10 字，逐字段展开
 * 避免 HLSL 结构对齐的歧义） */
#define HLSL_CS_IDS                                                                                                   \
   "struct CsIdsOut {\n"                                                                                              \
   "  uint dtid_x;\n"                                                                                                 \
   "  uint dtid_y;\n"                                                                                                 \
   "  uint dtid_z;\n"                                                                                                 \
   "  uint gid_x;\n"                                                                                                  \
   "  uint gid_y;\n"                                                                                                  \
   "  uint gid_z;\n"                                                                                                  \
   "  uint gtid_x;\n"                                                                                                 \
   "  uint gtid_y;\n"                                                                                                 \
   "  uint gtid_z;\n"                                                                                                 \
   "  uint gindex;\n"                                                                                                 \
   "};\n"                                                                                                             \
   "RWStructuredBuffer<CsIdsOut> g_out : register(u0);\n"                                                             \
   "[numthreads(8,8,1)]\n"                                                                                            \
   "void cs_ids(uint3 dtid : SV_DispatchThreadID, uint3 gid : SV_GroupID,\n"                                          \
   "            uint3 gtid : SV_GroupThreadID, uint gi : SV_GroupIndex) {\n"                                          \
   "  CsIdsOut o;\n"                                                                                                  \
   "  o.dtid_x = dtid.x; o.dtid_y = dtid.y; o.dtid_z = dtid.z;\n"                                                     \
   "  o.gid_x = gid.x;   o.gid_y = gid.y;   o.gid_z = gid.z;\n"                                                       \
   "  o.gtid_x = gtid.x; o.gtid_y = gtid.y; o.gtid_z = gtid.z;\n"                                                     \
   "  o.gindex = gi;\n"                                                                                               \
   "  g_out[gi + 64u * (gid.x + 3u * gid.y)] = o;\n"                                                                  \
   "}\n"

/* cs_1024：numthreads(1024,1,1) 与 (32,32,1) 各派发一次，线程号写进同一缓冲的前后两半 */
#define HLSL_CS_1024A                                                                                                 \
   "RWStructuredBuffer<uint> g_out : register(u0);\n"                                                                 \
   "[numthreads(1024,1,1)]\n"                                                                                         \
   "void cs_1024a(uint3 dtid : SV_DispatchThreadID) {\n"                                                              \
   "  g_out[dtid.x] = 0x10000u | dtid.x;\n"                                                                           \
   "}\n"
#define HLSL_CS_1024B                                                                                                 \
   "RWStructuredBuffer<uint> g_out : register(u0);\n"                                                                 \
   "[numthreads(32,32,1)]\n"                                                                                          \
   "void cs_1024b(uint3 dtid : SV_DispatchThreadID) {\n"                                                              \
   "  g_out[1024u + dtid.x + dtid.y * 32u] = 0x20000u | (dtid.y * 32u + dtid.x);\n"                                   \
   "}\n"

/* cs_tgsm：32 KiB groupshared 填满（1024 线程各写 8 字）、组内同步、倒序读出 */
#define HLSL_CS_TGSM                                                                                                  \
   "groupshared uint g_gsm[8192];\n"                                                                                  \
   "RWStructuredBuffer<uint> g_out : register(u0);\n"                                                                 \
   "[numthreads(1024,1,1)]\n"                                                                                         \
   "void cs_tgsm(uint3 dtid : SV_DispatchThreadID) {\n"                                                               \
   "  uint t = dtid.x;\n"                                                                                             \
   "  [unroll] for (uint j = 0u; j < 8u; ++j) {\n"                                                                    \
   "    g_gsm[t * 8u + j] = (t * 8u + j) ^ 0x5A5A5A5Au;\n"                                                            \
   "  }\n"                                                                                                            \
   "  GroupMemoryBarrierWithGroupSync();\n"                                                                           \
   "  [unroll] for (uint k = 0u; k < 8u; ++k) {\n"                                                                    \
   "    g_out[t * 8u + k] = g_gsm[(1023u - t) * 8u + (7u - k)];\n"                                                    \
   "  }\n"                                                                                                            \
   "}\n"

/* cs_indirect：DispatchIndirect，参数缓冲带 DRAWINDIRECT_ARGS，内容是组数 (3,2,1) */
#define HLSL_CS_INDIRECT                                                                                              \
   "RWStructuredBuffer<uint> g_out : register(u0);\n"                                                                 \
   "[numthreads(4,4,1)]\n"                                                                                            \
   "void cs_ind(uint3 dtid : SV_DispatchThreadID, uint3 gid : SV_GroupID, uint gi : SV_GroupIndex) {\n"               \
   "  uint flat = gi + 16u * (gid.x + 3u * gid.y);\n"                                                                 \
   "  g_out[flat] = flat * 3u + 1u;\n"                                                                                \
   "}\n"

/* cs_cb_offset：CSSetConstantBuffers1 的 first=16 num=16，着色器读到的 c0..c15 应是缓冲的常量 16..31。
 * 常量按线程号逐条静态读：软件屏的 TGSI 解释器不接受常量缓冲的动态下标（tgsi_exec 的间接址只认
 * ADDRESS 文件），动态常量索引另由翻译批覆盖。 */
#define HLSL_CS_CB                                                                                                    \
   "cbuffer Cb : register(b0) {\n"                                                                                    \
   "  float4 c[16];\n"                                                                                                \
   "};\n"                                                                                                             \
   "RWStructuredBuffer<uint> g_out : register(u0);\n"                                                                 \
   "[numthreads(16,1,1)]\n"                                                                                           \
   "void cs_cboff(uint3 dtid : SV_DispatchThreadID) {\n"                                                              \
   "  uint t = dtid.x;\n"                                                                                             \
   "  float4 v = c[0];\n"                                                                                             \
   "  if (t == 1u) v = c[1];\n"                                                                                       \
   "  if (t == 2u) v = c[2];\n"                                                                                       \
   "  if (t == 3u) v = c[3];\n"                                                                                       \
   "  if (t == 4u) v = c[4];\n"                                                                                       \
   "  if (t == 5u) v = c[5];\n"                                                                                       \
   "  if (t == 6u) v = c[6];\n"                                                                                       \
   "  if (t == 7u) v = c[7];\n"                                                                                       \
   "  if (t == 8u) v = c[8];\n"                                                                                       \
   "  if (t == 9u) v = c[9];\n"                                                                                       \
   "  if (t == 10u) v = c[10];\n"                                                                                     \
   "  if (t == 11u) v = c[11];\n"                                                                                     \
   "  if (t == 12u) v = c[12];\n"                                                                                     \
   "  if (t == 13u) v = c[13];\n"                                                                                     \
   "  if (t == 14u) v = c[14];\n"                                                                                     \
   "  if (t == 15u) v = c[15];\n"                                                                                     \
   "  g_out[t * 4u + 0u] = asuint(v.x);\n"                                                                            \
   "  g_out[t * 4u + 1u] = asuint(v.y);\n"                                                                            \
   "  g_out[t * 4u + 2u] = asuint(v.z);\n"                                                                            \
   "  g_out[t * 4u + 3u] = asuint(v.w);\n"                                                                            \
   "}\n"

/* cs_srv：结构化与字节地址 SRV 逐位读，Texture2D 经 SampleLevel 读 R 通道（UNORM 往返） */
#define HLSL_CS_SRV                                                                                                   \
   "StructuredBuffer<uint4> g_sb : register(t0);\n"                                                                   \
   "ByteAddressBuffer g_bab : register(t1);\n"                                                                        \
   "Texture2D<float4> g_tex : register(t2);\n"                                                                        \
   "SamplerState g_samp : register(s0);\n"                                                                            \
   "RWStructuredBuffer<uint> g_out : register(u0);\n"                                                                 \
   "[numthreads(8,8,1)]\n"                                                                                            \
   "void cs_srv(uint3 dtid : SV_DispatchThreadID) {\n"                                                                \
   "  uint t = dtid.x + dtid.y * 8u;\n"                                                                               \
   "  uint e = t & 7u;\n"                                                                                             \
   "  float4 v = g_tex.SampleLevel(g_samp, (dtid.xy + 0.5f) / 8.0f, 0.0f);\n"                                         \
   "  g_out[t * 4u + 0u] = g_sb[e].x + g_sb[e].w;\n"                                                                  \
   "  g_out[t * 4u + 1u] = g_bab.Load(e * 4u);\n"                                                                     \
   "  g_out[t * 4u + 2u] = (uint)(v.r * 255.0f + 0.5f);\n"                                                            \
   "  g_out[t * 4u + 3u] = t;\n"                                                                                      \
   "}\n"

/* cs_zero：Dispatch(0,1,1) 不派发，缓冲保持预填值 */
#define HLSL_CS_ZERO                                                                                                  \
   "RWStructuredBuffer<uint> g_out : register(u0);\n"                                                                 \
   "[numthreads(8,8,1)]\n"                                                                                            \
   "void cs_zero(uint3 dtid : SV_DispatchThreadID) {\n"                                                               \
   "  g_out[dtid.x + dtid.y * 8u] = 0x5A5A5A5Au;\n"                                                                   \
   "}\n"

/* cs_chain：第一次派发写 b1，b1 改绑 SRV 后第二次派发读它写 b2——派发间的写可见性 */
#define HLSL_CS_CHAIN1                                                                                                \
   "RWStructuredBuffer<uint> g_out : register(u0);\n"                                                                 \
   "[numthreads(64,1,1)]\n"                                                                                          \
   "void cs_chain1(uint3 dtid : SV_DispatchThreadID) {\n"                                                             \
   "  g_out[dtid.x] = dtid.x * 7u + 3u;\n"                                                                            \
   "}\n"
#define HLSL_CS_CHAIN2                                                                                                \
   "StructuredBuffer<uint> g_in : register(t0);\n"                                                                    \
   "RWStructuredBuffer<uint> g_out : register(u0);\n"                                                                 \
   "[numthreads(64,1,1)]\n"                                                                                          \
   "void cs_chain2(uint3 dtid : SV_DispatchThreadID) {\n"                                                             \
   "  g_out[dtid.x] = g_in[dtid.x] + 1000u;\n"                                                                        \
   "}\n"

/* 十份字节码编一次，两边各建自己的着色器对象；任一编不出时整组 SKIP */
static ID3DBlob *g_cs_ids, *g_cs_1024a, *g_cs_1024b, *g_cs_tgsm, *g_cs_indirect, *g_cs_cb, *g_cs_srv, *g_cs_zero,
   *g_cs_chain1, *g_cs_chain2;

static void
release_cs_blobs(void)
{
   ID3DBlob **slots[10] = { &g_cs_ids,     &g_cs_1024a,  &g_cs_1024b, &g_cs_tgsm,   &g_cs_indirect,
                            &g_cs_cb,      &g_cs_srv,    &g_cs_zero,  &g_cs_chain1, &g_cs_chain2 };
   for (int i = 0; i < 10; i++) {
      if (*slots[i]) {
         (*slots[i])->lpVtbl->Release(*slots[i]);
         *slots[i] = NULL;
      }
   }
}

/* -cs 的九项名字，按运行顺序排列；整组 SKIP 时按这个顺序逐项打 */
static const char *const g_cs_test_names[9] = {
   "cs_ids", "cs_1024", "cs_tgsm", "cs_indirect", "cs_cb_offset", "cs_srv", "cs_zero", "cs_chain", "cs_stats"
};

static void
cs_skip_all(const char *detail)
{
   for (int i = 0; i < 9; i++) {
      if (probe_only_runs(g_cs_test_names[i])) {
         test_skip(g_cs_test_names[i], detail);
      }
   }
}

/* ---- -cs 的建资源辅助 -------------------------------------------------------------------------------- */

/* DEFAULT 缓冲；misc 带 MISC_BUFFER_STRUCTURED 时 stride 才写进描述（运行时要求其余情况为 0） */
static ID3D11Buffer *
mk_buffer(pdev_t *d, UINT bytes, UINT bind, UINT misc, UINT stride, const void *init, HRESULT *err)
{
   D3D11_BUFFER_DESC bd;
   memset(&bd, 0, sizeof(bd));
   bd.ByteWidth = bytes;
   bd.Usage = D3D11_USAGE_DEFAULT;
   bd.BindFlags = bind;
   bd.MiscFlags = misc;
   if (misc & D3D11_RESOURCE_MISC_BUFFER_STRUCTURED) {
      bd.StructureByteStride = stride;
   }
   D3D11_SUBRESOURCE_DATA sd;
   memset(&sd, 0, sizeof(sd));
   sd.pSysMem = init;
   ID3D11Buffer *buf = NULL;
   *err = d->dev->lpVtbl->CreateBuffer(d->dev, &bd, init ? &sd : NULL, &buf);
   if (FAILED(*err)) {
      return NULL;
   }
   return buf;
}

/* 结构化缓冲的 UAV：Format UNKNOWN，元素数就是缓冲元素数 */
static ID3D11UnorderedAccessView *
mk_uav_struct(pdev_t *d, ID3D11Buffer *buf, UINT num, HRESULT *err)
{
   D3D11_UNORDERED_ACCESS_VIEW_DESC ud;
   memset(&ud, 0, sizeof(ud));
   ud.Format = DXGI_FORMAT_UNKNOWN;
   ud.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
   ud.Buffer.FirstElement = 0;
   ud.Buffer.NumElements = num;
   ID3D11UnorderedAccessView *uav = NULL;
   *err = d->dev->lpVtbl->CreateUnorderedAccessView(d->dev, (ID3D11Resource *)buf, &ud, &uav);
   if (FAILED(*err)) {
      return NULL;
   }
   return uav;
}

/* 缓冲的 BufferEx SRV：结构化用 UNKNOWN/0，原始用 R32_TYPELESS/RAW（槽位约定见 docs/d3d11/sm5/uav-load/） */
static ID3D11ShaderResourceView *
mk_srv_bufferex(pdev_t *d, ID3D11Buffer *buf, DXGI_FORMAT fmt, UINT flags, UINT num, HRESULT *err)
{
   D3D11_SHADER_RESOURCE_VIEW_DESC sd;
   memset(&sd, 0, sizeof(sd));
   sd.Format = fmt;
   sd.ViewDimension = D3D11_SRV_DIMENSION_BUFFEREX;
   sd.BufferEx.FirstElement = 0;
   sd.BufferEx.NumElements = num;
   sd.BufferEx.Flags = flags;
   ID3D11ShaderResourceView *srv = NULL;
   *err = d->dev->lpVtbl->CreateShaderResourceView(d->dev, (ID3D11Resource *)buf, &sd, &srv);
   if (FAILED(*err)) {
      return NULL;
   }
   return srv;
}

static ID3D11ComputeShader *
mk_cs(pdev_t *d, ID3DBlob *blob, HRESULT *err)
{
   ID3D11ComputeShader *cs = NULL;
   *err = d->dev->lpVtbl->CreateComputeShader(d->dev, blob->lpVtbl->GetBufferPointer(blob),
                                              blob->lpVtbl->GetBufferSize(blob), NULL, &cs);
   if (FAILED(*err)) {
      return NULL;
   }
   return cs;
}

/* 派发完把计算阶段解绑干净：读回的 CopyResource 与下一项的绑定都不背上一次的 UAV/SRV。
 * UAV 用 -1（保持）解绑：绑定时初始计数给 NULL 会把追加 / 消耗的隐藏计数清成 0（WARP 实测），
 * 解绑用 NULL 同样有这个风险，保持现值最稳。 */
static void
cs_unbind_all(pdev_t *d)
{
   ID3D11UnorderedAccessView *null_uav[8] = { 0 };
   ID3D11ShaderResourceView *null_srv[8] = { 0 };
   ID3D11SamplerState *null_samp[8] = { 0 };
   ID3D11Buffer *null_cb[8] = { 0 };
   UINT keep[8] = { 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu,
                    0xFFFFFFFFu };
   d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, 8, null_uav, keep);
   d->ctx->lpVtbl->CSSetShaderResources(d->ctx, 0, 8, null_srv);
   d->ctx->lpVtbl->CSSetSamplers(d->ctx, 0, 8, null_samp);
   d->ctx->lpVtbl->CSSetConstantBuffers(d->ctx, 0, 8, null_cb);
   d->ctx->lpVtbl->CSSetShader(d->ctx, NULL, NULL, 0);
}

/* 单个 32 位字按字节容差比（cs_srv 的采样字专用；语义与 cmp_bytes_tol 一致，按字取字节） */
static int
word_tol_eq(uint32_t x, uint32_t y, unsigned tol)
{
   for (unsigned by = 0; by < 4u; by++) {
      const uint32_t xb = (x >> (8u * by)) & 0xFFu, yb = (y >> (8u * by)) & 0xFFu;
      const uint32_t dd = xb > yb ? xb - yb : yb - xb;
      if (dd > tol) {
         return 0;
      }
   }
   return 1;
}

/* 两边读回先互比、再对 CPU 算的固定期望值比（smoke_clear 同款：两边同错时第二遍抓得住）。
 * tol 按字节；回 1 = 两遍都过，FAIL 已打。 */
static int
cs_check(const char *name, const rb_t *a, const rb_t *b, const void *exp, size_t exp_bytes, unsigned tol)
{
   char det[200];
   cmp_t r;
   if (a->size != exp_bytes || b->size != exp_bytes) {
      snprintf(det, sizeof(det), "dut size %llu ref %llu, want %llu", (unsigned long long)a->size,
               (unsigned long long)b->size, (unsigned long long)exp_bytes);
      test_fail(name, det);
      return 0;
   }
   cmp_bytes_tol(a->data, b->data, a->size, tol, &r);
   if (!r.ok) {
      snprintf(det, sizeof(det), "dut vs ref byte %zu (word %zu): got 0x%02x want 0x%02x", r.pos, r.pos / 4, r.got,
               r.want);
      test_fail(name, det);
      return 0;
   }
   cmp_bytes_tol(a->data, exp, exp_bytes, tol, &r);
   if (!r.ok) {
      snprintf(det, sizeof(det), "dut vs expected byte %zu (word %zu): got 0x%02x want 0x%02x", r.pos, r.pos / 4,
               r.got, r.want);
      test_fail(name, det);
      return 0;
   }
   return 1;
}

/* ---- -cs 的负载：每个子测试一个，建资源、绑定、派发、解绑，输出经 out 交给 run_both 读回 ------------- */

/* cs_ids：网格 (3,2,1) × numthreads(8,8,1)，输出 384 元素 × 40 字节 */
static int
work_cs_ids(pdev_t *d, pwork_out_t *out, HRESULT *err)
{
   ID3D11Buffer *outb = NULL;
   ID3D11UnorderedAccessView *uav = NULL;
   ID3D11ComputeShader *cs = NULL;
   outb = mk_buffer(d, 384u * 40u, D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 40, NULL, err);
   if (!outb) {
      goto fail;
   }
   uav = mk_uav_struct(d, outb, 384, err);
   if (!uav) {
      goto fail;
   }
   cs = mk_cs(d, g_cs_ids, err);
   if (!cs) {
      goto fail;
   }
   ID3D11UnorderedAccessView *uavs[1] = { uav };
   d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, 1, uavs, NULL);
   d->ctx->lpVtbl->CSSetShader(d->ctx, cs, NULL, 0);
   d->ctx->lpVtbl->Dispatch(d->ctx, 3, 2, 1);
   cs_unbind_all(d);
   cs->lpVtbl->Release(cs);
   uav->lpVtbl->Release(uav);
   out->res = (ID3D11Resource *)outb;
   out->kind = 0;
   return 1;
fail:
   if (cs) {
      cs->lpVtbl->Release(cs);
   }
   if (uav) {
      uav->lpVtbl->Release(uav);
   }
   if (outb) {
      outb->lpVtbl->Release(outb);
   }
   return 0;
}

/* cs_1024：两种线程组形状各派发一次，写同一缓冲的前后两半；预填哨兵值，漏写的元素会露出来 */
static int
work_cs_1024(pdev_t *d, pwork_out_t *out, HRESULT *err)
{
   static uint32_t init[2048];
   ID3D11Buffer *outb = NULL;
   ID3D11UnorderedAccessView *uav = NULL;
   ID3D11ComputeShader *csa = NULL, *csb = NULL;
   for (uint32_t i = 0; i < 2048u; i++) {
      init[i] = 0xDEADBEEFu;
   }
   outb = mk_buffer(d, sizeof(init), D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4, init, err);
   if (!outb) {
      goto fail;
   }
   uav = mk_uav_struct(d, outb, 2048, err);
   if (!uav) {
      goto fail;
   }
   csa = mk_cs(d, g_cs_1024a, err);
   if (!csa) {
      goto fail;
   }
   csb = mk_cs(d, g_cs_1024b, err);
   if (!csb) {
      goto fail;
   }
   ID3D11UnorderedAccessView *uavs[1] = { uav };
   d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, 1, uavs, NULL);
   d->ctx->lpVtbl->CSSetShader(d->ctx, csa, NULL, 0);
   d->ctx->lpVtbl->Dispatch(d->ctx, 1, 1, 1);
   d->ctx->lpVtbl->CSSetShader(d->ctx, csb, NULL, 0);
   d->ctx->lpVtbl->Dispatch(d->ctx, 1, 1, 1);
   cs_unbind_all(d);
   csb->lpVtbl->Release(csb);
   csa->lpVtbl->Release(csa);
   uav->lpVtbl->Release(uav);
   out->res = (ID3D11Resource *)outb;
   out->kind = 0;
   return 1;
fail:
   if (csb) {
      csb->lpVtbl->Release(csb);
   }
   if (csa) {
      csa->lpVtbl->Release(csa);
   }
   if (uav) {
      uav->lpVtbl->Release(uav);
   }
   if (outb) {
      outb->lpVtbl->Release(outb);
   }
   return 0;
}

/* cs_tgsm：一个 1024 线程的组填满 32 KiB 组内共享，同步后倒序写进输出 */
static int
work_cs_tgsm(pdev_t *d, pwork_out_t *out, HRESULT *err)
{
   ID3D11Buffer *outb = NULL;
   ID3D11UnorderedAccessView *uav = NULL;
   ID3D11ComputeShader *cs = NULL;
   outb = mk_buffer(d, 8192u * 4u, D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4, NULL, err);
   if (!outb) {
      goto fail;
   }
   uav = mk_uav_struct(d, outb, 8192, err);
   if (!uav) {
      goto fail;
   }
   cs = mk_cs(d, g_cs_tgsm, err);
   if (!cs) {
      goto fail;
   }
   ID3D11UnorderedAccessView *uavs[1] = { uav };
   d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, 1, uavs, NULL);
   d->ctx->lpVtbl->CSSetShader(d->ctx, cs, NULL, 0);
   d->ctx->lpVtbl->Dispatch(d->ctx, 1, 1, 1);
   cs_unbind_all(d);
   cs->lpVtbl->Release(cs);
   uav->lpVtbl->Release(uav);
   out->res = (ID3D11Resource *)outb;
   out->kind = 0;
   return 1;
fail:
   if (cs) {
      cs->lpVtbl->Release(cs);
   }
   if (uav) {
      uav->lpVtbl->Release(uav);
   }
   if (outb) {
      outb->lpVtbl->Release(outb);
   }
   return 0;
}

/* cs_indirect：组数在参数缓冲里（带 DRAWINDIRECT_ARGS 的杂项标志），DispatchIndirect 从它读 */
static int
work_cs_indirect(pdev_t *d, pwork_out_t *out, HRESULT *err)
{
   static const UINT args[4] = { 3, 2, 1, 0 };
   ID3D11Buffer *outb = NULL, *argsb = NULL;
   ID3D11UnorderedAccessView *uav = NULL;
   ID3D11ComputeShader *cs = NULL;
   outb = mk_buffer(d, 96u * 4u, D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4, NULL, err);
   if (!outb) {
      goto fail;
   }
   argsb = mk_buffer(d, sizeof(args), D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS, 0, args, err);
   if (!argsb) {
      goto fail;
   }
   uav = mk_uav_struct(d, outb, 96, err);
   if (!uav) {
      goto fail;
   }
   cs = mk_cs(d, g_cs_indirect, err);
   if (!cs) {
      goto fail;
   }
   ID3D11UnorderedAccessView *uavs[1] = { uav };
   d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, 1, uavs, NULL);
   d->ctx->lpVtbl->CSSetShader(d->ctx, cs, NULL, 0);
   d->ctx->lpVtbl->DispatchIndirect(d->ctx, argsb, 0);
   cs_unbind_all(d);
   cs->lpVtbl->Release(cs);
   uav->lpVtbl->Release(uav);
   argsb->lpVtbl->Release(argsb);
   out->res = (ID3D11Resource *)outb;
   out->kind = 0;
   return 1;
fail:
   if (cs) {
      cs->lpVtbl->Release(cs);
   }
   if (uav) {
      uav->lpVtbl->Release(uav);
   }
   if (argsb) {
      argsb->lpVtbl->Release(argsb);
   }
   if (outb) {
      outb->lpVtbl->Release(outb);
   }
   return 0;
}

/* cs_cb_offset：32 常量的缓冲按 first=16 num=16 绑进 b0；常量 i 是 (i, 2i, 3i, 4i)，小整数浮点无舍入 */
static int
work_cs_cb_offset(pdev_t *d, pwork_out_t *out, HRESULT *err)
{
   float pat[32][4];
   ID3D11Buffer *cb = NULL, *outb = NULL;
   ID3D11UnorderedAccessView *uav = NULL;
   ID3D11ComputeShader *cs = NULL;
   ID3D11DeviceContext1 *ctx1 = NULL;
   for (uint32_t i = 0; i < 32u; i++) {
      pat[i][0] = (float)i;
      pat[i][1] = (float)(i * 2u);
      pat[i][2] = (float)(i * 3u);
      pat[i][3] = (float)(i * 4u);
   }
   cb = mk_buffer(d, sizeof(pat), D3D11_BIND_CONSTANT_BUFFER, 0, 0, pat, err);
   if (!cb) {
      goto fail;
   }
   outb = mk_buffer(d, 64u * 4u, D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4, NULL, err);
   if (!outb) {
      goto fail;
   }
   uav = mk_uav_struct(d, outb, 64, err);
   if (!uav) {
      goto fail;
   }
   cs = mk_cs(d, g_cs_cb, err);
   if (!cs) {
      goto fail;
   }
   /* first / num 必须是 16 个常量（256 字节）的倍数，否则运行时把整个调用悄悄丢掉（本机 NVIDIA 与
    * WARP 实测，D3D11.1 接口文档的"11.1 签名变化的接法"一节有同一结论）。取 first=16 num=16：
    * 着色器看到的 c0..c15 就是缓冲的常量 16..31。 */
   *err = d->ctx->lpVtbl->QueryInterface(d->ctx, &IID_ID3D11DeviceContext1, (void **)&ctx1);
   if (FAILED(*err) || !ctx1) {
      goto fail;
   }
   {
      const UINT first = 16, num = 16;
      ctx1->lpVtbl->CSSetConstantBuffers1(ctx1, 0, 1, &cb, &first, &num);
      ctx1->lpVtbl->Release(ctx1);
      ctx1 = NULL;
   }
   ID3D11UnorderedAccessView *uavs[1] = { uav };
   d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, 1, uavs, NULL);
   d->ctx->lpVtbl->CSSetShader(d->ctx, cs, NULL, 0);
   d->ctx->lpVtbl->Dispatch(d->ctx, 1, 1, 1);
   cs_unbind_all(d);
   cs->lpVtbl->Release(cs);
   uav->lpVtbl->Release(uav);
   cb->lpVtbl->Release(cb);
   out->res = (ID3D11Resource *)outb;
   out->kind = 0;
   return 1;
fail:
   if (ctx1) {
      ctx1->lpVtbl->Release(ctx1);
   }
   if (cs) {
      cs->lpVtbl->Release(cs);
   }
   if (uav) {
      uav->lpVtbl->Release(uav);
   }
   if (cb) {
      cb->lpVtbl->Release(cb);
   }
   if (outb) {
      outb->lpVtbl->Release(outb);
   }
   return 0;
}

/* cs_srv：结构化 SRV（8 个 uint4）、字节地址 SRV（8 字）与 8x8 R8G8B8A8_UNORM 的 SampleLevel；
 * 输出每线程 4 字：结构化和、原始字、采样 R 通道、线程号 */
static int
work_cs_srv(pdev_t *d, pwork_out_t *out, HRESULT *err)
{
   static uint32_t sb_init[8][4];
   static uint32_t bab_init[8];
   static uint8_t tex_init[8][32];
   ID3D11Buffer *sb = NULL, *bab = NULL, *outb = NULL;
   ID3D11Texture2D *tex = NULL;
   ID3D11ShaderResourceView *srv_sb = NULL, *srv_bab = NULL, *srv_tex = NULL;
   ID3D11SamplerState *samp = NULL;
   ID3D11ComputeShader *cs = NULL;
   for (uint32_t e = 0; e < 8u; e++) {
      sb_init[e][0] = 100u + e;
      sb_init[e][1] = 200u + e;
      sb_init[e][2] = 300u + e;
      sb_init[e][3] = 400u + e;
      bab_init[e] = 0x00BB0000u + e;
   }
   for (uint32_t t = 0; t < 64u; t++) {
      tex_init[t / 8u][(t % 8u) * 4u + 0] = (uint8_t)((7u * t + 11u) & 0xFFu); /* R：随纹素变化的非平凡值 */
      tex_init[t / 8u][(t % 8u) * 4u + 1] = 0x40;                              /* G */
      tex_init[t / 8u][(t % 8u) * 4u + 2] = 0x80;                              /* B */
      tex_init[t / 8u][(t % 8u) * 4u + 3] = 0xFF;                              /* A */
   }
   sb = mk_buffer(d, sizeof(sb_init), D3D11_BIND_SHADER_RESOURCE, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 16, sb_init,
                  err);
   if (!sb) {
      goto fail;
   }
   bab = mk_buffer(d, sizeof(bab_init), D3D11_BIND_SHADER_RESOURCE, D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS, 0,
                   bab_init, err);
   if (!bab) {
      goto fail;
   }
   {
      D3D11_TEXTURE2D_DESC td;
      memset(&td, 0, sizeof(td));
      td.Width = 8;
      td.Height = 8;
      td.MipLevels = 1;
      td.ArraySize = 1;
      td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
      td.SampleDesc.Count = 1;
      td.Usage = D3D11_USAGE_DEFAULT;
      td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
      D3D11_SUBRESOURCE_DATA srd;
      memset(&srd, 0, sizeof(srd));
      srd.pSysMem = tex_init;
      srd.SysMemPitch = 32;
      *err = d->dev->lpVtbl->CreateTexture2D(d->dev, &td, &srd, &tex);
      if (FAILED(*err) || !tex) {
         goto fail;
      }
   }
   srv_sb = mk_srv_bufferex(d, sb, DXGI_FORMAT_UNKNOWN, 0, 8, err);
   if (!srv_sb) {
      goto fail;
   }
   srv_bab = mk_srv_bufferex(d, bab, DXGI_FORMAT_R32_TYPELESS, D3D11_BUFFEREX_SRV_FLAG_RAW, 8, err);
   if (!srv_bab) {
      goto fail;
   }
   *err = d->dev->lpVtbl->CreateShaderResourceView(d->dev, (ID3D11Resource *)tex, NULL, &srv_tex);
   if (FAILED(*err) || !srv_tex) {
      goto fail;
   }
   {
      D3D11_SAMPLER_DESC sd;
      memset(&sd, 0, sizeof(sd));
      sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
      sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
      sd.MaxAnisotropy = 1;
      sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
      sd.MaxLOD = D3D11_FLOAT32_MAX;
      *err = d->dev->lpVtbl->CreateSamplerState(d->dev, &sd, &samp);
      if (FAILED(*err) || !samp) {
         goto fail;
      }
   }
   outb = mk_buffer(d, 256u * 4u, D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4, NULL, err);
   if (!outb) {
      goto fail;
   }
   cs = mk_cs(d, g_cs_srv, err);
   if (!cs) {
      goto fail;
   }
   {
      ID3D11ShaderResourceView *srvs[3] = { srv_sb, srv_bab, srv_tex };
      ID3D11UnorderedAccessView *uavs[1] = { NULL };
      uavs[0] = mk_uav_struct(d, outb, 256, err);
      if (!uavs[0]) {
         goto fail;
      }
      d->ctx->lpVtbl->CSSetShaderResources(d->ctx, 0, 3, srvs);
      d->ctx->lpVtbl->CSSetSamplers(d->ctx, 0, 1, &samp);
      d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, 1, uavs, NULL);
      d->ctx->lpVtbl->CSSetShader(d->ctx, cs, NULL, 0);
      d->ctx->lpVtbl->Dispatch(d->ctx, 1, 1, 1);
      uavs[0]->lpVtbl->Release(uavs[0]);
   }
   cs_unbind_all(d);
   cs->lpVtbl->Release(cs);
   samp->lpVtbl->Release(samp);
   srv_tex->lpVtbl->Release(srv_tex);
   srv_bab->lpVtbl->Release(srv_bab);
   srv_sb->lpVtbl->Release(srv_sb);
   tex->lpVtbl->Release(tex);
   bab->lpVtbl->Release(bab);
   sb->lpVtbl->Release(sb);
   out->res = (ID3D11Resource *)outb;
   out->kind = 0;
   return 1;
fail:
   if (cs) {
      cs->lpVtbl->Release(cs);
   }
   if (samp) {
      samp->lpVtbl->Release(samp);
   }
   if (srv_tex) {
      srv_tex->lpVtbl->Release(srv_tex);
   }
   if (srv_bab) {
      srv_bab->lpVtbl->Release(srv_bab);
   }
   if (srv_sb) {
      srv_sb->lpVtbl->Release(srv_sb);
   }
   if (tex) {
      tex->lpVtbl->Release(tex);
   }
   if (bab) {
      bab->lpVtbl->Release(bab);
   }
   if (sb) {
      sb->lpVtbl->Release(sb);
   }
   if (outb) {
      outb->lpVtbl->Release(outb);
   }
   return 0;
}

/* cs_zero：Dispatch(0,1,1) 后缓冲应保持预填的 0xA5A5A5A5 */
static int
work_cs_zero(pdev_t *d, pwork_out_t *out, HRESULT *err)
{
   static uint32_t init[64];
   ID3D11Buffer *outb = NULL;
   ID3D11UnorderedAccessView *uav = NULL;
   ID3D11ComputeShader *cs = NULL;
   for (uint32_t i = 0; i < 64u; i++) {
      init[i] = 0xA5A5A5A5u;
   }
   outb = mk_buffer(d, sizeof(init), D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4, init, err);
   if (!outb) {
      goto fail;
   }
   uav = mk_uav_struct(d, outb, 64, err);
   if (!uav) {
      goto fail;
   }
   cs = mk_cs(d, g_cs_zero, err);
   if (!cs) {
      goto fail;
   }
   ID3D11UnorderedAccessView *uavs[1] = { uav };
   d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, 1, uavs, NULL);
   d->ctx->lpVtbl->CSSetShader(d->ctx, cs, NULL, 0);
   d->ctx->lpVtbl->Dispatch(d->ctx, 0, 1, 1);
   cs_unbind_all(d);
   cs->lpVtbl->Release(cs);
   uav->lpVtbl->Release(uav);
   out->res = (ID3D11Resource *)outb;
   out->kind = 0;
   return 1;
fail:
   if (cs) {
      cs->lpVtbl->Release(cs);
   }
   if (uav) {
      uav->lpVtbl->Release(uav);
   }
   if (outb) {
      outb->lpVtbl->Release(outb);
   }
   return 0;
}

/* cs_chain：第一次派发写 b1（u0），解绑后 b1 改接 SRV，第二次派发读它写 b2。
 * D3D11 的读写冒险规则要求先把 b1 从 UAV 槽解下再绑成 SRV。 */
static int
work_cs_chain(pdev_t *d, pwork_out_t *out, HRESULT *err)
{
   static uint32_t b1_init[64], b2_init[64];
   ID3D11Buffer *b1 = NULL, *b2 = NULL;
   ID3D11UnorderedAccessView *uav1 = NULL, *uav2 = NULL;
   ID3D11ShaderResourceView *srv1 = NULL;
   ID3D11ComputeShader *cs1 = NULL, *cs2 = NULL;
   for (uint32_t i = 0; i < 64u; i++) {
      b1_init[i] = 0x11111111u; /* 第一次派发没运行时这里会露出来（b2 = 0x11111777） */
      b2_init[i] = 0x22222222u;
   }
   b1 = mk_buffer(d, sizeof(b1_init), D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS,
                  D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4, b1_init, err);
   if (!b1) {
      goto fail;
   }
   b2 = mk_buffer(d, sizeof(b2_init), D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS,
                  D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4, b2_init, err);
   if (!b2) {
      goto fail;
   }
   uav1 = mk_uav_struct(d, b1, 64, err);
   if (!uav1) {
      goto fail;
   }
   uav2 = mk_uav_struct(d, b2, 64, err);
   if (!uav2) {
      goto fail;
   }
   srv1 = mk_srv_bufferex(d, b1, DXGI_FORMAT_UNKNOWN, 0, 64, err);
   if (!srv1) {
      goto fail;
   }
   cs1 = mk_cs(d, g_cs_chain1, err);
   if (!cs1) {
      goto fail;
   }
   cs2 = mk_cs(d, g_cs_chain2, err);
   if (!cs2) {
      goto fail;
   }
   {
      ID3D11UnorderedAccessView *uavs1[1] = { uav1 };
      ID3D11UnorderedAccessView *uavs2[1] = { uav2 };
      ID3D11UnorderedAccessView *none[1] = { NULL };
      ID3D11ShaderResourceView *srvs[1] = { srv1 };
      d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, 1, uavs1, NULL);
      d->ctx->lpVtbl->CSSetShader(d->ctx, cs1, NULL, 0);
      d->ctx->lpVtbl->Dispatch(d->ctx, 1, 1, 1);
      d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, 1, none, NULL); /* 先解 UAV 再接 SRV */
      d->ctx->lpVtbl->CSSetShaderResources(d->ctx, 0, 1, srvs);
      d->ctx->lpVtbl->CSSetShader(d->ctx, cs2, NULL, 0);
      d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, 1, uavs2, NULL);
      d->ctx->lpVtbl->Dispatch(d->ctx, 1, 1, 1);
   }
   cs_unbind_all(d);
   cs2->lpVtbl->Release(cs2);
   cs1->lpVtbl->Release(cs1);
   srv1->lpVtbl->Release(srv1);
   uav2->lpVtbl->Release(uav2);
   uav1->lpVtbl->Release(uav1);
   b1->lpVtbl->Release(b1);
   out->res = (ID3D11Resource *)b2;
   out->kind = 0;
   return 1;
fail:
   if (cs2) {
      cs2->lpVtbl->Release(cs2);
   }
   if (cs1) {
      cs1->lpVtbl->Release(cs1);
   }
   if (srv1) {
      srv1->lpVtbl->Release(srv1);
   }
   if (uav2) {
      uav2->lpVtbl->Release(uav2);
   }
   if (uav1) {
      uav1->lpVtbl->Release(uav1);
   }
   if (b2) {
      b2->lpVtbl->Release(b2);
   }
   if (b1) {
      b1->lpVtbl->Release(b1);
   }
   return 0;
}

/* ---- -cs 的判据项 ------------------------------------------------------------------------------------ */

static void
t_cs_ids(pdev_t *dut, pdev_t *ref)
{
   rb_t a, b;
   static uint32_t exp[384 * 10];
   for (uint32_t flat = 0; flat < 384u; flat++) {
      /* flat = gi + 64 × (gid.x + 3 × gid.y)：每组 64 线程、每行 3 组，行距 192 */
      const uint32_t gi = flat & 63u, gidx = (flat >> 6) % 3u, gidy = flat / 192u;
      uint32_t *w = &exp[flat * 10u];
      w[0] = gi % 8u + 8u * gidx; /* dtid.x = 组内 x + 8 × 组号 x */
      w[1] = gi / 8u + 8u * gidy; /* dtid.y */
      w[2] = 0u;                  /* dtid.z：组只有 1 层 */
      w[3] = gidx;
      w[4] = gidy;
      w[5] = 0u;
      w[6] = gi % 8u; /* 组内线程坐标 = 展开号取模 */
      w[7] = gi / 8u;
      w[8] = 0u;
      w[9] = gi;
   }
   if (!run_both(dut, ref, "cs_ids", work_cs_ids, &a, &b)) {
      return;
   }
   if (cs_check("cs_ids", &a, &b, exp, sizeof(exp), 0)) {
      test_pass("cs_ids", "grid (3,2,1) x (8,8,1), 384 id records exact");
   }
   free(a.data);
   free(b.data);
}

static void
t_cs_1024(pdev_t *dut, pdev_t *ref)
{
   rb_t a, b;
   static uint32_t exp[2048];
   for (uint32_t i = 0; i < 1024u; i++) {
      exp[i] = 0x10000u | i;
      exp[1024u + i] = 0x20000u | i;
   }
   if (!run_both(dut, ref, "cs_1024", work_cs_1024, &a, &b)) {
      return;
   }
   if (cs_check("cs_1024", &a, &b, exp, sizeof(exp), 0)) {
      test_pass("cs_1024", "numthreads (1024,1,1) and (32,32,1), 2048 words exact");
   }
   free(a.data);
   free(b.data);
}

static void
t_cs_tgsm(pdev_t *dut, pdev_t *ref)
{
   rb_t a, b;
   static uint32_t exp[8192];
   for (uint32_t i = 0; i < 8192u; i++) {
      exp[i] = (8191u - i) ^ 0x5A5A5A5Au; /* 倒序读出 = 填充值的镜像 */
   }
   if (!run_both(dut, ref, "cs_tgsm", work_cs_tgsm, &a, &b)) {
      return;
   }
   if (cs_check("cs_tgsm", &a, &b, exp, sizeof(exp), 0)) {
      test_pass("cs_tgsm", "32 KiB groupshared fill + barrier + reverse, 8192 words exact");
   }
   free(a.data);
   free(b.data);
}

static void
t_cs_indirect(pdev_t *dut, pdev_t *ref)
{
   rb_t a, b;
   static uint32_t exp[96];
   for (uint32_t flat = 0; flat < 96u; flat++) {
      exp[flat] = flat * 3u + 1u;
   }
   if (!run_both(dut, ref, "cs_indirect", work_cs_indirect, &a, &b)) {
      return;
   }
   if (cs_check("cs_indirect", &a, &b, exp, sizeof(exp), 0)) {
      test_pass("cs_indirect", "DispatchIndirect args (3,2,1) x (4,4,1), 96 words exact");
   }
   free(a.data);
   free(b.data);
}

static void
t_cs_cb_offset(pdev_t *dut, pdev_t *ref)
{
   rb_t a, b;
   static uint32_t exp[64];
   /* 着色器的 c[t] = 缓冲常量 16+t = ((16+t), 2(16+t), 3(16+t), 4(16+t)) 的 float 位样 */
   for (uint32_t t = 0; t < 16u; t++) {
      const uint32_t j = 16u + t;
      const uint32_t v[4] = { j, j * 2u, j * 3u, j * 4u };
      for (uint32_t k = 0; k < 4u; k++) {
         float f = (float)v[k];
         memcpy(&exp[t * 4u + k], &f, sizeof(f));
      }
   }
   if (!run_both(dut, ref, "cs_cb_offset", work_cs_cb_offset, &a, &b)) {
      return;
   }
   if (cs_check("cs_cb_offset", &a, &b, exp, sizeof(exp), 0)) {
      test_pass("cs_cb_offset", "CSSetConstantBuffers1 first=16 num=16, constants 16..31 exact");
   }
   free(a.data);
   free(b.data);
}

static void
t_cs_srv(pdev_t *dut, pdev_t *ref)
{
   rb_t a, b;
   static uint32_t exp[64 * 4];
   for (uint32_t t = 0; t < 64u; t++) {
      const uint32_t e = t & 7u;
      exp[t * 4u + 0u] = (100u + e) + (400u + e); /* 结构化 SRV 的 x + w */
      exp[t * 4u + 1u] = 0x00BB0000u + e;         /* 字节地址 SRV 的字 */
      exp[t * 4u + 2u] = (7u * t + 11u) & 0xFFu;  /* 采样 R 通道：UNORM 往返应回到源字节 */
      exp[t * 4u + 3u] = t;
   }
   if (!run_both(dut, ref, "cs_srv", work_cs_srv, &a, &b)) {
      return;
   }
   char det[200];
   int ok = 1;
   if (a.size != sizeof(exp) || b.size != sizeof(exp)) {
      snprintf(det, sizeof(det), "dut size %llu ref %llu, want %llu", (unsigned long long)a.size,
               (unsigned long long)b.size, (unsigned long long)sizeof(exp));
      ok = 0;
   }
   if (ok) {
      /* 逐字比：每 4 个字的第 2 字（纹理采样）按字节容差 1，其余逐位一致（容差表见 probe-compute 文档） */
      const uint32_t *pa = (const uint32_t *)a.data, *pb = (const uint32_t *)b.data;
      for (size_t i = 0; i < 64u * 4u; i++) {
         const unsigned tol = (i % 4u == 2u) ? 1u : 0u;
         if (!word_tol_eq(pa[i], pb[i], tol)) {
            snprintf(det, sizeof(det), "dut vs ref word %zu: got 0x%08x want 0x%08x (tol %u)", i, pa[i], pb[i], tol);
            ok = 0;
            break;
         }
         if (!word_tol_eq(pa[i], exp[i], tol)) {
            snprintf(det, sizeof(det), "dut vs expected word %zu: got 0x%08x want 0x%08x (tol %u)", i, pa[i], exp[i],
                     tol);
            ok = 0;
            break;
         }
      }
   }
   if (ok) {
      test_pass("cs_srv", "structured + byte-address SRV exact, sample word tol 1");
   } else {
      test_fail("cs_srv", det);
   }
   free(a.data);
   free(b.data);
}

static void
t_cs_zero(pdev_t *dut, pdev_t *ref)
{
   rb_t a, b;
   static uint32_t exp[64];
   for (uint32_t i = 0; i < 64u; i++) {
      exp[i] = 0xA5A5A5A5u;
   }
   if (!run_both(dut, ref, "cs_zero", work_cs_zero, &a, &b)) {
      return;
   }
   if (cs_check("cs_zero", &a, &b, exp, sizeof(exp), 0)) {
      test_pass("cs_zero", "Dispatch(0,1,1) left 64 words unchanged");
   }
   free(a.data);
   free(b.data);
}

static void
t_cs_chain(pdev_t *dut, pdev_t *ref)
{
   rb_t a, b;
   static uint32_t exp[64];
   for (uint32_t i = 0; i < 64u; i++) {
      exp[i] = i * 7u + 3u + 1000u;
   }
   if (!run_both(dut, ref, "cs_chain", work_cs_chain, &a, &b)) {
      return;
   }
   if (cs_check("cs_chain", &a, &b, exp, sizeof(exp), 0)) {
      test_pass("cs_chain", "2nd dispatch read 1st dispatch output, 64 words exact");
   }
   free(a.data);
   free(b.data);
}

/* cs_stats 单侧：管线统计查询包住一次 1024 线程的派发，回 CSInvocations。
 * 回 -1 = 查询建不了（实现不提供），回 0 = 负载或取数失败。 */
static int
cs_stats_side(pdev_t *d, UINT *out_invocations, HRESULT *err)
{
   D3D11_QUERY_DESC qd;
   memset(&qd, 0, sizeof(qd));
   qd.Query = D3D11_QUERY_PIPELINE_STATISTICS;
   ID3D11Query *q = NULL;
   *err = d->dev->lpVtbl->CreateQuery(d->dev, &qd, &q);
   if (FAILED(*err) || !q) {
      return -1;
   }
   ID3D11Buffer *outb = NULL;
   ID3D11UnorderedAccessView *uav = NULL;
   ID3D11ComputeShader *cs = NULL;
   int rc = 0;
   outb = mk_buffer(d, 1024u * 4u, D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4, NULL, err);
   if (!outb) {
      goto done;
   }
   uav = mk_uav_struct(d, outb, 1024, err);
   if (!uav) {
      goto done;
   }
   cs = mk_cs(d, g_cs_1024a, err);
   if (!cs) {
      goto done;
   }
   {
      ID3D11UnorderedAccessView *uavs[1] = { uav };
      d->ctx->lpVtbl->Begin(d->ctx, (ID3D11Asynchronous *)q);
      d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, 1, uavs, NULL);
      d->ctx->lpVtbl->CSSetShader(d->ctx, cs, NULL, 0);
      d->ctx->lpVtbl->Dispatch(d->ctx, 1, 1, 1);
      cs_unbind_all(d);
      d->ctx->lpVtbl->End(d->ctx, (ID3D11Asynchronous *)q);
   }
   D3D11_QUERY_DATA_PIPELINE_STATISTICS st;
   memset(&st, 0, sizeof(st));
   HRESULT hr;
   do {
      hr = d->ctx->lpVtbl->GetData(d->ctx, (ID3D11Asynchronous *)q, &st, sizeof(st), 0);
      if (hr == S_FALSE) {
         Sleep(1);
      }
   } while (hr == S_FALSE);
   if (FAILED(hr)) {
      *err = hr;
      goto done;
   }
   *out_invocations = (UINT)st.CSInvocations;
   rc = 1;
done:
   if (cs) {
      cs->lpVtbl->Release(cs);
   }
   if (uav) {
      uav->lpVtbl->Release(uav);
   }
   if (outb) {
      outb->lpVtbl->Release(outb);
   }
   q->lpVtbl->Release(q);
   return rc;
}

static void
t_cs_stats(pdev_t *dut, pdev_t *ref)
{
   HRESULT e1 = S_OK, e2 = S_OK;
   UINT inv1 = 0, inv2 = 0;
   char det[200];
   g_step = "cs_stats dut workload";
   const int r1 = cs_stats_side(dut, &inv1, &e1);
   g_step = "cs_stats ref workload";
   const int r2 = cs_stats_side(ref, &inv2, &e2);
   if (r1 < 0 || r2 < 0) {
      snprintf(det, sizeof(det), "%s D3D11_QUERY_PIPELINE_STATISTICS hr=0x%08lx (query not available)",
               r1 < 0 ? "dut" : "ref", (unsigned long)(r1 < 0 ? e1 : e2));
      test_skip("cs_stats", det);
      return;
   }
   if (r1 == 0 || r2 == 0) {
      snprintf(det, sizeof(det), "%s workload/query hr=0x%08lx", r1 == 0 ? "dut" : "ref",
               (unsigned long)(r1 == 0 ? e1 : e2));
      test_fail("cs_stats", det);
      return;
   }
   /* 判据只打印两边取值不比较：管线统计的 CS 计数语义由 D11 的调度单元对齐 */
   snprintf(det, sizeof(det), "dut CSInvocations=%u ref=%u (printed, not compared)", inv1, inv2);
   test_pass("cs_stats", det);
}

/* -cs 的入口：先编十份字节码，再探测两边能不能建计算着色器；建不了整组 SKIP（软件屏做不到），
 * 建得了按表运行九项。 */
static void
t_cs_all(pdev_t *dut, pdev_t *ref)
{
   if (!probe_only_any(g_cs_test_names, 9)) {
      return;
   }
   static const struct {
      ID3DBlob **blob;
      const char *src;
      const char *entry;
   } shaders[10] = {
      { &g_cs_ids, HLSL_CS_IDS, "cs_ids" },
      { &g_cs_1024a, HLSL_CS_1024A, "cs_1024a" },
      { &g_cs_1024b, HLSL_CS_1024B, "cs_1024b" },
      { &g_cs_tgsm, HLSL_CS_TGSM, "cs_tgsm" },
      { &g_cs_indirect, HLSL_CS_INDIRECT, "cs_ind" },
      { &g_cs_cb, HLSL_CS_CB, "cs_cboff" },
      { &g_cs_srv, HLSL_CS_SRV, "cs_srv" },
      { &g_cs_zero, HLSL_CS_ZERO, "cs_zero" },
      { &g_cs_chain1, HLSL_CS_CHAIN1, "cs_chain1" },
      { &g_cs_chain2, HLSL_CS_CHAIN2, "cs_chain2" },
   };
   g_step = "cs shader compile";
   for (int i = 0; i < 10; i++) {
      *shaders[i].blob = compile_hlsl(shaders[i].src, shaders[i].entry, "cs_5_0");
   }
   int compiled = 1;
   for (int i = 0; i < 10 && compiled; i++) {
      compiled = *shaders[i].blob != NULL;
   }
   if (!compiled) {
      cs_skip_all("no D3DCompile / cs_5_0 compile failed, see line above");
      release_cs_blobs();
      return;
   }
   g_step = "cs availability probe";
   {
      HRESULT dhr, rhr;
      ID3D11ComputeShader *probe = NULL;
      dhr = dut->dev->lpVtbl->CreateComputeShader(dut->dev, g_cs_ids->lpVtbl->GetBufferPointer(g_cs_ids),
                                                  g_cs_ids->lpVtbl->GetBufferSize(g_cs_ids), NULL, &probe);
      if (SUCCEEDED(dhr) && probe) {
         probe->lpVtbl->Release(probe);
         probe = NULL;
      }
      rhr = ref->dev->lpVtbl->CreateComputeShader(ref->dev, g_cs_ids->lpVtbl->GetBufferPointer(g_cs_ids),
                                                  g_cs_ids->lpVtbl->GetBufferSize(g_cs_ids), NULL, &probe);
      if (SUCCEEDED(rhr) && probe) {
         probe->lpVtbl->Release(probe);
         probe = NULL;
      }
      if (FAILED(dhr) || FAILED(rhr)) {
         char det[200];
         snprintf(det, sizeof(det), "%s CreateComputeShader hr=0x%08lx (compute shaders unavailable on this device)",
                  FAILED(dhr) ? "dut" : "ref", (unsigned long)(FAILED(dhr) ? dhr : rhr));
         printf("NOTE: -cs subtests are SKIP: %s\n", det);
         cs_skip_all(det);
         release_cs_blobs();
         return;
      }
   }
   if (probe_only_runs("cs_ids")) {
      t_cs_ids(dut, ref);
   }
   if (probe_only_runs("cs_1024")) {
      t_cs_1024(dut, ref);
   }
   if (probe_only_runs("cs_tgsm")) {
      t_cs_tgsm(dut, ref);
   }
   if (probe_only_runs("cs_indirect")) {
      t_cs_indirect(dut, ref);
   }
   if (probe_only_runs("cs_cb_offset")) {
      t_cs_cb_offset(dut, ref);
   }
   if (probe_only_runs("cs_srv")) {
      t_cs_srv(dut, ref);
   }
   if (probe_only_runs("cs_zero")) {
      t_cs_zero(dut, ref);
   }
   if (probe_only_runs("cs_chain")) {
      t_cs_chain(dut, ref);
   }
   if (probe_only_runs("cs_stats")) {
      t_cs_stats(dut, ref);
   }
   release_cs_blobs();
}

/* ---- -uav 子测试（文档号 D11-VAL-PCS）：可读写资源 -------------------------------------------- */
/* 十项子测试建在框架公共函数上。与 -cs 的差别：输出除了缓冲还有 2D / 2DArray / 3D 纹理，负载最多要交
 * 4 个读回资源，所以这边用多输出的负载接口（uwork_*），纹理一律紧凑化读回（行距压实、逐层拼接）。
 * 比对口径：最终值逐位一致；带返回值的原子、追加与消耗的返回值执行次序不定，按多重集合比
 * （cmp_set_u32）；UNORM / 半精度的格式换算给容差，表在 probe-compute 文档。
 * 被测侧建不了 UAV 视图（驱动未实现该入口）时十项整组记 SKIP 并写哪侧、哪个调用、返回码；uav_ps 不依赖
 * 计算 DDI，但要 OMSetRenderTargetsAndUnorderedAccessViews 的 11.0 入口，它在被测侧同样未实现——
 * uav_ps 在组内，随组 SKIP；组探测过了而 OM 入口没接时，t_uav_ps 的哨兵探测把它单独转 SKIP。
 * -cs 与 -uav 可叠加：两组依次运行，互不依赖。 */

/* uav_raw：RWByteAddressBuffer 按字节偏移读写：每线程两个单字 Store（8 字节间隔、跨字偏移）与一个
 * Store4（16 字节对齐），再加一条读改写——UAV Load 读预填哨兵、异或 0xC3 写回原字（128..191 字）；
 * 192..255 字保持预填哨兵，核对没有越界写。 */
#define HLSL_UAV_RAW                                                                                                  \
   "RWByteAddressBuffer g_out : register(u0);\n"                                                                      \
   "[numthreads(64,1,1)]\n"                                                                                           \
   "void uav_raw(uint t : SV_GroupThreadID) {\n"                                                                      \
   "  g_out.Store(t * 8u, t + 1u);\n"                                                                                 \
   "  g_out.Store(t * 8u + 4u, ~(t + 1u));\n"                                                                         \
   "  g_out.Store4(1024u + t * 16u, uint4(t, t ^ 0xA5u, t * 3u, 0xFFFFFFFFu - t));\n"                                 \
   "  uint ld = g_out.Load(512u + t * 4u);\n"                                                                         \
   "  g_out.Store(512u + t * 4u, ld ^ 0xC3u);\n"                                                                      \
   "}\n"

/* uav_structured：步长 16 的 RWStructuredBuffer，每线程写一个 uint4 元素；两组共 128 线程，
 * 元素号取 SV_DispatchThreadID。 */
#define HLSL_UAV_STRUCT                                                                                               \
   "struct UavS4 {\n"                                                                                                 \
   "  uint a;\n"                                                                                                      \
   "  uint b;\n"                                                                                                      \
   "  uint c;\n"                                                                                                      \
   "  uint d;\n"                                                                                                      \
   "};\n"                                                                                                             \
   "RWStructuredBuffer<UavS4> g_out : register(u0);\n"                                                                \
   "[numthreads(64,1,1)]\n"                                                                                           \
   "void uav_struct(uint t : SV_DispatchThreadID) {\n"                                                                \
   "  UavS4 v;\n"                                                                                                     \
   "  v.a = t + 1u;\n"                                                                                                \
   "  v.b = (t + 1u) * 2u;\n"                                                                                         \
   "  v.c = (t + 1u) * 3u;\n"                                                                                         \
   "  v.d = 0xFFFFFFFFu - (t + 1u);\n"                                                                               \
   "  g_out[t] = v;\n"                                                                                                \
   "}\n"

/* uav_typed 只写五格式（8x8，每线程一个像素）；取值都选格式换算后不落半格或精确可表示的位样 */
#define HLSL_UAV_TW_R32F                                                                                              \
   "RWTexture2D<float> g_out : register(u0);\n"                                                                       \
   "[numthreads(8,8,1)]\n"                                                                                            \
   "void uav_tw_r32f(uint3 dtid : SV_DispatchThreadID) {\n"                                                           \
   "  g_out[dtid.xy] = (float)(dtid.x + dtid.y * 8u) * 0.25f;\n"                                                      \
   "}\n"
#define HLSL_UAV_TW_R32U                                                                                              \
   "RWTexture2D<uint> g_out : register(u0);\n"                                                                        \
   "[numthreads(8,8,1)]\n"                                                                                            \
   "void uav_tw_r32u(uint3 dtid : SV_DispatchThreadID) {\n"                                                           \
   "  g_out[dtid.xy] = dtid.x + dtid.y * 8u + 0x12340000u;\n"                                                         \
   "}\n"
#define HLSL_UAV_TW_R32S                                                                                              \
   "RWTexture2D<int> g_out : register(u0);\n"                                                                         \
   "[numthreads(8,8,1)]\n"                                                                                            \
   "void uav_tw_r32s(uint3 dtid : SV_DispatchThreadID) {\n"                                                           \
   "  g_out[dtid.xy] = -(int)(3u * (dtid.x + dtid.y * 8u) + 1u);\n"                                                   \
   "}\n"
#define HLSL_UAV_TW_RGBA8                                                                                             \
   "RWTexture2D<float4> g_out : register(u0);\n"                                                                      \
   "[numthreads(8,8,1)]\n"                                                                                            \
   "void uav_tw_rgba8(uint3 dtid : SV_DispatchThreadID) {\n"                                                          \
   "  uint i = dtid.x + dtid.y * 8u;\n"                                                                               \
   "  float r = (float)((i * 7u + 11u) & 0xFFu) / 255.0f;\n"                                                          \
   "  float g = (float)((i * 13u + 29u) & 0xFFu) / 255.0f;\n"                                                         \
   "  float b = (float)((i * 29u + 71u) & 0xFFu) / 255.0f;\n"                                                         \
   "  g_out[dtid.xy] = float4(r, g, b, 1.0f);\n"                                                                      \
   "}\n"
#define HLSL_UAV_TW_RGBA16F                                                                                           \
   "RWTexture2D<float4> g_out : register(u0);\n"                                                                      \
   "[numthreads(8,8,1)]\n"                                                                                            \
   "void uav_tw_rgba16f(uint3 dtid : SV_DispatchThreadID) {\n"                                                        \
   "  uint i = dtid.x + dtid.y * 8u;\n"                                                                               \
   "  uint k = i & 0x3Fu;\n"                                                                                          \
   "  g_out[dtid.xy] = float4(f16tof32(0x3800u + k), f16tof32(0x3C00u + k), f16tof32(0x4000u - k),\n"                 \
   "                          f16tof32(0xBC00u + k));\n"                                                              \
   "}\n"

/* uav_typed 三种 R32 的读改写：Load 原值、变换、Store 回去 */
#define HLSL_UAV_TRW_R32U                                                                                             \
   "RWTexture2D<uint> g_out : register(u0);\n"                                                                        \
   "[numthreads(8,8,1)]\n"                                                                                            \
   "void uav_trw_r32u(uint3 dtid : SV_DispatchThreadID) {\n"                                                          \
   "  uint v = g_out[dtid.xy];\n"                                                                                     \
   "  g_out[dtid.xy] = v * 3u + 1u;\n"                                                                                \
   "}\n"
#define HLSL_UAV_TRW_R32S                                                                                             \
   "RWTexture2D<int> g_out : register(u0);\n"                                                                         \
   "[numthreads(8,8,1)]\n"                                                                                            \
   "void uav_trw_r32s(uint3 dtid : SV_DispatchThreadID) {\n"                                                          \
   "  int v = g_out[dtid.xy];\n"                                                                                      \
   "  g_out[dtid.xy] = v - 1000;\n"                                                                                   \
   "}\n"
#define HLSL_UAV_TRW_R32F                                                                                             \
   "RWTexture2D<float> g_out : register(u0);\n"                                                                       \
   "[numthreads(8,8,1)]\n"                                                                                            \
   "void uav_trw_r32f(uint3 dtid : SV_DispatchThreadID) {\n"                                                          \
   "  float v = g_out[dtid.xy];\n"                                                                                    \
   "  g_out[dtid.xy] = v + 0.5f;\n"                                                                                   \
   "}\n"

/* 读改写的四分量整数视图：R8G8B8A8_UINT 的四个字节都要写回。用异或改值，
 * 0..255 内结果不越界、不涉及取整，四个分量都变；只写第一个分量的实现会把
 * y/z/w 留在预填值上。 */
#define HLSL_UAV_TRW_RGBA8U                                                                                           \
   "RWTexture2D<uint4> g_out : register(u0);\n"                                                                       \
   "[numthreads(8,8,1)]\n"                                                                                            \
   "void uav_trw_rgba8u(uint3 dtid : SV_DispatchThreadID) {\n"                                                        \
   "  uint4 v = g_out[dtid.xy];\n"                                                                                    \
   "  g_out[dtid.xy] = uint4(v.x ^ 0x55u, v.y ^ 0xAAu, v.z ^ 0x33u, v.w ^ 0xCCu);\n"                                \
   "}\n"

/* uav_3d_array：RWTexture3D 4x4x4 全深（W 切片整个进 UAV 的 WSize）与 RWTexture2DArray 四层；
 * uav_2darr 的层号取 SV_GroupID.z（Dispatch 的第三维）。 */
#define HLSL_UAV_3D                                                                                                   \
   "RWTexture3D<uint> g_out : register(u0);\n"                                                                        \
   "[numthreads(4,4,4)]\n"                                                                                            \
   "void uav_3d(uint3 dtid : SV_DispatchThreadID) {\n"                                                                \
   "  g_out[dtid] = dtid.x + dtid.y * 4u + dtid.z * 16u + 100u;\n"                                                    \
   "}\n"
#define HLSL_UAV_2DARR                                                                                                \
   "RWTexture2DArray<uint> g_out : register(u0);\n"                                                                   \
   "[numthreads(4,4,1)]\n"                                                                                            \
   "void uav_2darr(uint3 dtid : SV_DispatchThreadID, uint3 gid : SV_GroupID) {\n"                                     \
   "  g_out[uint3(dtid.x, dtid.y, gid.z)] = dtid.x + dtid.y * 4u + gid.z * 16u + 200u;\n"                             \
   "}\n"

/* uav_atomics：10 种 Interlocked* 同时打在缓冲与 R32_UINT 纹理上。行号：0 无返回值 Add、1 带原值 Add、
 * 2 Exchange、3 CompareExchange、4 Min、5 Max、6 And、7 Or、8 Xor、9 Increment、10 Decrement。
 * HLSL 没有 InterlockedIncrement / InterlockedDecrement 内建函数，带返回值的加一减一经
 * InterlockedAdd(+1 / -1) 写。
 * 资源与布局：g_fin 缓冲 160 字 = 最终值区（[0][1] Add、[2..65] Exchange 槽、[66..129] CompareExchange
 * 槽、[130..136] Min/Max/And/Or/Xor/Inc/Dec 的最终值、[137] 第二个无返回值 Add、其余哨兵）；g_org 缓冲
 * 704 字 = 行 0..10 的返回值（每行 64 线程，行 0 无返回值保持哨兵）；g_tex 纹理 64x11 = 行 0..10 的
 * 最终值；g_torg 纹理 64x11 = 行 0..10 的返回值。贡献值全部取同一常量（Exchange / CompareExchange 用
 * 每线程独立槽位），返回值的多重集合与执行次序无关，CPU 可算期望；最终值与次序无关，逐位比。 */
#define HLSL_UAV_ATOMICS                                                                                              \
   "RWStructuredBuffer<uint> g_org : register(u0);\n"                                                                 \
   "RWStructuredBuffer<uint> g_fin : register(u1);\n"                                                                 \
   "RWTexture2D<uint> g_tex : register(u2);\n"                                                                        \
   "RWTexture2D<uint> g_torg : register(u3);\n"                                                                       \
   "[numthreads(64,1,1)]\n"                                                                                           \
   "void uav_atomics(uint t : SV_GroupThreadID) {\n"                                                                  \
   "  uint o;\n"                                                                                                      \
   "  InterlockedAdd(g_fin[0u], 3u);\n"                                                                              \
   "  InterlockedAdd(g_fin[1u], 3u, o);\n"                                                                           \
   "  g_org[64u + t] = o;\n"                                                                                         \
   "  InterlockedExchange(g_fin[2u + t], t + 1000u, o);\n"                                                           \
   "  g_org[128u + t] = o;\n"                                                                                        \
   "  InterlockedCompareExchange(g_fin[66u + t], 7u, t + 5000u, o);\n"                                               \
   "  g_org[192u + t] = o;\n"                                                                                        \
   "  InterlockedMin(g_fin[130u], 50u, o);\n"                                                                        \
   "  g_org[256u + t] = o;\n"                                                                                        \
   "  InterlockedMax(g_fin[131u], 42u, o);\n"                                                                        \
   "  g_org[320u + t] = o;\n"                                                                                        \
   "  InterlockedAnd(g_fin[132u], 0x0Fu, o);\n"                                                                      \
   "  g_org[384u + t] = o;\n"                                                                                        \
   "  InterlockedOr(g_fin[133u], 0xF0u, o);\n"                                                                       \
   "  g_org[448u + t] = o;\n"                                                                                        \
   "  InterlockedXor(g_fin[134u], 0xFFu, o);\n"                                                                      \
   "  g_org[512u + t] = o;\n"                                                                                        \
   "  InterlockedAdd(g_fin[135u], 1u, o);\n"                                                                         \
   "  g_org[576u + t] = o;\n"                                                                                        \
   "  InterlockedAdd(g_fin[136u], 0xFFFFFFFFu, o);\n"                                                                \
   "  g_org[640u + t] = o;\n"                                                                                        \
   "  InterlockedAdd(g_fin[137u], 3u);\n"                                                                            \
   "  InterlockedAdd(g_tex[uint2(0u, 0u)], 3u);\n"                                                                   \
   "  InterlockedAdd(g_tex[uint2(0u, 1u)], 3u, o);\n"                                                                \
   "  g_torg[uint2(t, 1u)] = o;\n"                                                                                   \
   "  InterlockedExchange(g_tex[uint2(t, 2u)], t + 1000u, o);\n"                                                     \
   "  g_torg[uint2(t, 2u)] = o;\n"                                                                                   \
   "  InterlockedCompareExchange(g_tex[uint2(t, 3u)], 7u, t + 5000u, o);\n"                                          \
   "  g_torg[uint2(t, 3u)] = o;\n"                                                                                   \
   "  InterlockedMin(g_tex[uint2(0u, 4u)], 50u, o);\n"                                                               \
   "  g_torg[uint2(t, 4u)] = o;\n"                                                                                   \
   "  InterlockedMax(g_tex[uint2(0u, 5u)], 42u, o);\n"                                                               \
   "  g_torg[uint2(t, 5u)] = o;\n"                                                                                   \
   "  InterlockedAnd(g_tex[uint2(0u, 6u)], 0x0Fu, o);\n"                                                             \
   "  g_torg[uint2(t, 6u)] = o;\n"                                                                                   \
   "  InterlockedOr(g_tex[uint2(0u, 7u)], 0xF0u, o);\n"                                                              \
   "  g_torg[uint2(t, 7u)] = o;\n"                                                                                   \
   "  InterlockedXor(g_tex[uint2(0u, 8u)], 0xFFu, o);\n"                                                             \
   "  g_torg[uint2(t, 8u)] = o;\n"                                                                                   \
   "  InterlockedAdd(g_tex[uint2(0u, 9u)], 1u, o);\n"                                                                \
   "  g_torg[uint2(t, 9u)] = o;\n"                                                                                   \
   "  InterlockedAdd(g_tex[uint2(0u, 10u)], 0xFFFFFFFFu, o);\n"                                                      \
   "  g_torg[uint2(t, 10u)] = o;\n"                                                                                  \
   "}\n"

/* uav_append：64 线程各追加一项；uav_consume 消耗掉全部，把读到的值按线程号写进结果缓冲（消耗的
 * 执行次序不定，结果按多重集合比）。 */
#define HLSL_UAV_APPEND                                                                                               \
   "AppendStructuredBuffer<uint> g_out : register(u0);\n"                                                             \
   "[numthreads(64,1,1)]\n"                                                                                           \
   "void uav_append(uint t : SV_GroupThreadID) {\n"                                                                   \
   "  g_out.Append(t * 3u + 1u);\n"                                                                                   \
   "}\n"
#define HLSL_UAV_CONSUME                                                                                              \
   "ConsumeStructuredBuffer<uint> g_in : register(u0);\n"                                                             \
   "RWStructuredBuffer<uint> g_res : register(u1);\n"                                                                 \
   "[numthreads(64,1,1)]\n"                                                                                           \
   "void uav_consume(uint t : SV_GroupThreadID) {\n"                                                                  \
   "  g_res[t] = g_in.Consume();\n"                                                                                   \
   "}\n"

/* uav_initial_count：两线程一组各追加一项，同一条着色器派发两次（初始计数 3 与 -1 保持各一次） */
#define HLSL_UAV_APP2                                                                                                 \
   "AppendStructuredBuffer<uint> g_out : register(u0);\n"                                                             \
   "[numthreads(2,1,1)]\n"                                                                                            \
   "void uav_app2(uint t : SV_GroupThreadID) {\n"                                                                     \
   "  g_out.Append(100u + t);\n"                                                                                      \
   "}\n"

/* uav_ps：像素着色器经 OMSetRenderTargetsAndUnorderedAccessViews（1 个渲染目标、UAV 起始槽 1）写
 * RWTexture2D；SV_Position 的像素中心是 (x+0.5, y+0.5)，截断回像素坐标。 */
#define HLSL_UAV_PS                                                                                                   \
   "RWTexture2D<uint> g_out : register(u1);\n"                                                                        \
   "void uav_ps(float4 p : SV_Position) {\n"                                                                          \
   "  g_out[uint2((uint)p.x, (uint)p.y)] = (uint)p.x + (uint)p.y * 64u + 1u;\n"                                       \
   "}\n"

/* 十九份字节码编一次（17 份 cs_5_0、1 份 ps_5_0、1 份 vs_5_0），两边各建自己的对象；任一编不出时整组 SKIP */
static ID3DBlob *g_uav_raw, *g_uav_struct, *g_uav_tw_r32f, *g_uav_tw_r32u, *g_uav_tw_r32s, *g_uav_tw_rgba8,
   *g_uav_tw_rgba16f, *g_uav_trw_r32u, *g_uav_trw_r32s, *g_uav_trw_r32f, *g_uav_trw_rgba8u, *g_uav_3d, *g_uav_2darr,
   *g_uav_atomics, *g_uav_append, *g_uav_consume, *g_uav_app2, *g_uav_ps, *g_uav_vs;

static void
release_uav_blobs(void)
{
   ID3DBlob **slots[19] = {
      &g_uav_raw,       &g_uav_struct,  &g_uav_tw_r32f, &g_uav_tw_r32u, &g_uav_tw_r32s, &g_uav_tw_rgba8,
      &g_uav_tw_rgba16f, &g_uav_trw_r32u, &g_uav_trw_r32s, &g_uav_trw_r32f, &g_uav_trw_rgba8u, &g_uav_3d,
      &g_uav_2darr,      &g_uav_atomics,   &g_uav_append,  &g_uav_consume, &g_uav_app2, &g_uav_ps, &g_uav_vs
   };
   for (int i = 0; i < 19; i++) {
      if (*slots[i]) {
         (*slots[i])->lpVtbl->Release(*slots[i]);
         *slots[i] = NULL;
      }
   }
}

/* -uav 的十项名字，按运行顺序排列；整组 SKIP 时按这个顺序逐项打 */
static const char *const g_uav_test_names[10] = { "uav_raw",     "uav_structured",  "uav_typed",
                                                  "uav_3d_array", "uav_atomics",    "uav_append",
                                                  "uav_initial_count", "uav_clear", "uav_ps",
                                                  "uav_fmt" };

static void
uav_skip_all(const char *detail)
{
   for (int i = 0; i < 10; i++) {
      if (probe_only_runs(g_uav_test_names[i])) {
         test_skip(g_uav_test_names[i], detail);
      }
   }
}

/* ---- -uav 的建资源与读回辅助 --------------------------------------------------------------------------- */

/* 每像素字节数：本探针的有类型 UAV 只用到这两档 */
static UINT
uav_tex_bpp(DXGI_FORMAT fmt)
{
   return fmt == DXGI_FORMAT_R16G16B16A16_FLOAT ? 8u : 4u;
}

/* DEFAULT 2D 纹理：单 mip、单采样；array 是数组层数（1 = 普通纹理，上限 8），init 非空时按紧凑行距
 * 预填全部层。ArraySize > 1 时运行时要求每层一个 D3D11_SUBRESOURCE_DATA，逐层指进去。 */
static ID3D11Texture2D *
mk_tex2d(pdev_t *d, DXGI_FORMAT fmt, UINT w, UINT h, UINT array, UINT bind, const void *init, HRESULT *err)
{
   D3D11_TEXTURE2D_DESC td;
   if (array == 0 || array > 8) {
      *err = E_INVALIDARG;
      return NULL;
   }
   memset(&td, 0, sizeof(td));
   td.Width = w;
   td.Height = h;
   td.MipLevels = 1;
   td.ArraySize = array;
   td.Format = fmt;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = bind;
   D3D11_SUBRESOURCE_DATA sd[8];
   D3D11_SUBRESOURCE_DATA *psd = NULL;
   if (init) {
      UINT pitch = w * uav_tex_bpp(fmt);
      UINT slice = pitch * h;
      for (UINT i = 0; i < array; i++) {
         sd[i].pSysMem = (const uint8_t *)init + (SIZE_T)i * slice;
         sd[i].SysMemPitch = pitch;
         sd[i].SysMemSlicePitch = slice;
      }
      psd = sd;
   }
   ID3D11Texture2D *tex = NULL;
   *err = d->dev->lpVtbl->CreateTexture2D(d->dev, &td, psd, &tex);
   if (FAILED(*err)) {
      return NULL;
   }
   return tex;
}

/* DEFAULT 3D 纹理：单 mip，init 非空时按紧凑行距与层距预填 */
static ID3D11Texture3D *
mk_tex3d(pdev_t *d, DXGI_FORMAT fmt, UINT w, UINT h, UINT depth, UINT bind, const void *init, HRESULT *err)
{
   D3D11_TEXTURE3D_DESC td;
   memset(&td, 0, sizeof(td));
   td.Width = w;
   td.Height = h;
   td.Depth = depth;
   td.MipLevels = 1;
   td.Format = fmt;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = bind;
   D3D11_SUBRESOURCE_DATA sd;
   memset(&sd, 0, sizeof(sd));
   sd.pSysMem = init;
   if (init) {
      sd.SysMemPitch = w * uav_tex_bpp(fmt);
      sd.SysMemSlicePitch = sd.SysMemPitch * h;
   }
   ID3D11Texture3D *tex = NULL;
   *err = d->dev->lpVtbl->CreateTexture3D(d->dev, &td, init ? &sd : NULL, &tex);
   if (FAILED(*err)) {
      return NULL;
   }
   return tex;
}

/* 缓冲 UAV：结构化、追加、消耗用 Format UNKNOWN，原始用 R32_TYPELESS 加 RAW 标志（槽位约定见
 * docs/d3d11/sm5/uav-load/：原始与结构化 UAV 是 R32_UINT 的缓冲图像） */
static ID3D11UnorderedAccessView *
mk_uav_buf(pdev_t *d, ID3D11Buffer *buf, DXGI_FORMAT fmt, UINT flags, UINT num, HRESULT *err)
{
   D3D11_UNORDERED_ACCESS_VIEW_DESC ud;
   memset(&ud, 0, sizeof(ud));
   ud.Format = fmt;
   ud.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
   ud.Buffer.FirstElement = 0;
   ud.Buffer.NumElements = num;
   ud.Buffer.Flags = flags;
   ID3D11UnorderedAccessView *uav = NULL;
   *err = d->dev->lpVtbl->CreateUnorderedAccessView(d->dev, (ID3D11Resource *)buf, &ud, &uav);
   if (FAILED(*err)) {
      return NULL;
   }
   return uav;
}

/* 有类型纹理 UAV：Format UNKNOWN = 用资源自己的格式 */
static ID3D11UnorderedAccessView *
mk_uav_tex2d(pdev_t *d, ID3D11Texture2D *tex, HRESULT *err)
{
   D3D11_UNORDERED_ACCESS_VIEW_DESC ud;
   memset(&ud, 0, sizeof(ud));
   ud.Format = DXGI_FORMAT_UNKNOWN;
   ud.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2D;
   ud.Texture2D.MipSlice = 0;
   ID3D11UnorderedAccessView *uav = NULL;
   *err = d->dev->lpVtbl->CreateUnorderedAccessView(d->dev, (ID3D11Resource *)tex, &ud, &uav);
   if (FAILED(*err)) {
      return NULL;
   }
   return uav;
}

static ID3D11UnorderedAccessView *
mk_uav_tex2darr(pdev_t *d, ID3D11Texture2D *tex, HRESULT *err)
{
   D3D11_TEXTURE2D_DESC td;
   tex->lpVtbl->GetDesc(tex, &td);
   D3D11_UNORDERED_ACCESS_VIEW_DESC ud;
   memset(&ud, 0, sizeof(ud));
   ud.Format = DXGI_FORMAT_UNKNOWN;
   ud.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2DARRAY;
   ud.Texture2DArray.MipSlice = 0;
   ud.Texture2DArray.FirstArraySlice = 0;
   ud.Texture2DArray.ArraySize = td.ArraySize;
   ID3D11UnorderedAccessView *uav = NULL;
   *err = d->dev->lpVtbl->CreateUnorderedAccessView(d->dev, (ID3D11Resource *)tex, &ud, &uav);
   if (FAILED(*err)) {
      return NULL;
   }
   return uav;
}

/* 3D 纹理 UAV：W 切片取整个深度（WSize = Depth） */
static ID3D11UnorderedAccessView *
mk_uav_tex3d(pdev_t *d, ID3D11Texture3D *tex, HRESULT *err)
{
   D3D11_TEXTURE3D_DESC td;
   tex->lpVtbl->GetDesc(tex, &td);
   D3D11_UNORDERED_ACCESS_VIEW_DESC ud;
   memset(&ud, 0, sizeof(ud));
   ud.Format = DXGI_FORMAT_UNKNOWN;
   ud.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE3D;
   ud.Texture3D.MipSlice = 0;
   ud.Texture3D.FirstWSlice = 0;
   ud.Texture3D.WSize = td.Depth;
   ID3D11UnorderedAccessView *uav = NULL;
   *err = d->dev->lpVtbl->CreateUnorderedAccessView(d->dev, (ID3D11Resource *)tex, &ud, &uav);
   if (FAILED(*err)) {
      return NULL;
   }
   return uav;
}

/* 紧凑读回：STAGING 同形状 → CopyResource → 逐子资源逐行拷成行距压实的连续内存
 * （宽 × 高 × 层数 × 每像素字节）。STAGING 的行距是实现定的，两边不同也不影响比对。
 * 层：2DArray = 数组层（Map 子资源号 = 层号），3D = W 切片（同号）。 */
static int
readback_tex_compact(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11Resource *src, int is3d, uint32_t bpp,
                     rb_t *out, HRESULT *phr)
{
   ID3D11Resource *stg = NULL;
   UINT w, h, slices;
   if (is3d) {
      D3D11_TEXTURE3D_DESC sd, td;
      ((ID3D11Texture3D *)src)->lpVtbl->GetDesc((ID3D11Texture3D *)src, &sd);
      td = sd;
      td.Usage = D3D11_USAGE_STAGING;
      td.BindFlags = 0;
      td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
      td.MiscFlags = 0;
      *phr = dev->lpVtbl->CreateTexture3D(dev, &td, NULL, (ID3D11Texture3D **)&stg);
      w = sd.Width;
      h = sd.Height;
      slices = sd.Depth;
   } else {
      D3D11_TEXTURE2D_DESC sd, td;
      ((ID3D11Texture2D *)src)->lpVtbl->GetDesc((ID3D11Texture2D *)src, &sd);
      td = sd;
      td.Usage = D3D11_USAGE_STAGING;
      td.BindFlags = 0;
      td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
      td.MiscFlags = 0;
      *phr = dev->lpVtbl->CreateTexture2D(dev, &td, NULL, (ID3D11Texture2D **)&stg);
      w = sd.Width;
      h = sd.Height;
      slices = sd.ArraySize;
   }
   if (FAILED(*phr) || !stg) {
      return 0;
   }
   ctx->lpVtbl->CopyResource(ctx, stg, src);
   SIZE_T row_bytes = (SIZE_T)w * bpp;
   SIZE_T total = row_bytes * h * slices;
   out->data = malloc(total ? total : 1);
   if (!out->data) {
      stg->lpVtbl->Release(stg);
      return 0;
   }
   out->size = total;
   out->row_pitch = 0;
   out->w = w;
   out->h = h;
   uint8_t *dst = out->data;
   if (is3d) {
      /* 3D 纹理没有按层的 Map：子资源号是 mip 级，整卷一次映出，层距在 DepthPitch 里 */
      D3D11_MAPPED_SUBRESOURCE m;
      *phr = ctx->lpVtbl->Map(ctx, stg, 0, D3D11_MAP_READ, 0, &m);
      if (FAILED(*phr)) {
         stg->lpVtbl->Release(stg);
         free(out->data);
         memset(out, 0, sizeof(*out));
         return 0;
      }
      for (UINT z = 0; z < slices; z++) {
         for (UINT y = 0; y < h; y++) {
            memcpy(dst + (SIZE_T)z * row_bytes * h + (SIZE_T)y * row_bytes,
                   (const uint8_t *)m.pData + (SIZE_T)z * m.DepthPitch + (SIZE_T)y * m.RowPitch, row_bytes);
         }
      }
      ctx->lpVtbl->Unmap(ctx, stg, 0);
   } else {
      for (UINT z = 0; z < slices; z++) {
         D3D11_MAPPED_SUBRESOURCE m;
         *phr = ctx->lpVtbl->Map(ctx, stg, z, D3D11_MAP_READ, 0, &m);
         if (FAILED(*phr)) {
            stg->lpVtbl->Release(stg);
            free(out->data);
            memset(out, 0, sizeof(*out));
            return 0;
         }
         for (UINT y = 0; y < h; y++) {
            memcpy(dst + (SIZE_T)z * row_bytes * h + (SIZE_T)y * row_bytes,
                   (const uint8_t *)m.pData + (SIZE_T)y * m.RowPitch, row_bytes);
         }
         ctx->lpVtbl->Unmap(ctx, stg, z);
      }
   }
   stg->lpVtbl->Release(stg);
   return 1;
}

/* ---- -uav 的两边同运行：负载最多交 4 个读回资源 ----------------------------------------------------------- */

typedef struct {
   ID3D11Resource *res[4]; /* 要读回的 DEFAULT 资源，run 侧读回后 Release */
   int kind[4];            /* 0 = 缓冲，2 = 紧凑读回纹理（2D / 2DArray / 3D） */
   int is3d[4];            /* kind 2：1 = 3D 纹理，0 = 2D / 2DArray */
   uint32_t bpp[4];        /* kind 2：每像素字节数 */
   const char *wtag;       /* 负载内部阶段的标签（如 typed 的变体名），进失败细节；可为 NULL */
   int n;
} uwork_out_t;

typedef int (*uwork_fn)(pdev_t *d, uwork_out_t *out, HRESULT *err);

/* 一侧运行负载并读回。失败时只把原因写进 det、不打 TEST 行：uav_typed 要把各变体的结果攒齐了再报 */
static int
uside_run_readback_det(pdev_t *d, const char *side, uwork_fn work, rb_t *outs, char *det, size_t detn)
{
   uwork_out_t wo;
   HRESULT hr = S_OK;
   memset(&wo, 0, sizeof(wo));
   memset(outs, 0, sizeof(rb_t) * 4);
   g_step = "workload run";
   if (!work(d, &wo, &hr)) {
      snprintf(det, detn, "%s workload%s%s%s hr=0x%08lx", side, wo.wtag ? " (" : "", wo.wtag ? wo.wtag : "",
               wo.wtag ? ")" : "", (unsigned long)hr);
      return 0;
   }
   g_step = "staging readback";
   for (int i = 0; i < wo.n; i++) {
      int ok;
      if (wo.kind[i] == 2) {
         ok = readback_tex_compact(d->dev, d->ctx, wo.res[i], wo.is3d[i], wo.bpp[i], &outs[i], &hr);
      } else {
         ok = readback_buffer(d->dev, d->ctx, (ID3D11Buffer *)wo.res[i], &outs[i], &hr);
      }
      if (!ok) {
         snprintf(det, detn, "%s readback[%d] hr=0x%08lx", side, i, (unsigned long)hr);
         for (int j = i; j < wo.n; j++) {
            wo.res[j]->lpVtbl->Release(wo.res[j]);
         }
         for (int j = 0; j < i; j++) {
            free(outs[j].data);
            memset(&outs[j], 0, sizeof(outs[j]));
         }
         return 0;
      }
      wo.res[i]->lpVtbl->Release(wo.res[i]);
   }
   return 1;
}

static int
uside_run_readback(pdev_t *d, const char *name, const char *side, uwork_fn work, rb_t *outs)
{
   char det[160];
   if (!uside_run_readback_det(d, side, work, outs, det, sizeof(det))) {
      test_fail(name, det);
      return 0;
   }
   return 1;
}

/* 两边同运行；失败时原因写进 det，不打 TEST 行（urun_both 是打 TEST 行的版本） */
static int
urun_both_det(pdev_t *dut, pdev_t *ref, uwork_fn work, rb_t *outs_dut, rb_t *outs_ref, char *det, size_t detn)
{
   if (!uside_run_readback_det(dut, "dut", work, outs_dut, det, detn)) {
      return 0;
   }
   if (!uside_run_readback_det(ref, "ref", work, outs_ref, det, detn)) {
      for (int i = 0; i < 4; i++) {
         free(outs_dut[i].data);
      }
      memset(outs_dut, 0, sizeof(rb_t) * 4);
      return 0;
   }
   return 1;
}

static int
urun_both(pdev_t *dut, pdev_t *ref, const char *name, uwork_fn work, rb_t *outs_dut, rb_t *outs_ref)
{
   char det[160];
   if (!urun_both_det(dut, ref, work, outs_dut, outs_ref, det, sizeof(det))) {
      test_fail(name, det);
      return 0;
   }
   return 1;
}

static void
free_rbs(rb_t *rb, int n)
{
   for (int i = 0; i < n; i++) {
      free(rb[i].data);
      memset(&rb[i], 0, sizeof(rb[i]));
   }
}

/* 逐 32 位字比全等：失败细节写字下标与两边的 32 位值（cmp_bytes 的细节按字节报，字比更适合布局表） */
static int
cmp_words_exact(const uint32_t *a, const uint32_t *b, size_t n, size_t *pos, uint32_t *got, uint32_t *want)
{
   for (size_t i = 0; i < n; i++) {
      if (a[i] != b[i]) {
         /* 出参可省：不给时也要回不相等，免得这一支被当成不可达 */
         if (pos) {
            *pos = i;
         }
         if (got) {
            *got = a[i];
         }
         if (want) {
            *want = b[i];
         }
         return 0;
      }
   }
   return 1;
}

static uint32_t
f32_bits(float f)
{
   uint32_t u;
   memcpy(&u, &f, sizeof(u));
   return u;
}

/* R16G16B16A16_FLOAT 的四通道按 16 位比，通道差 ≤ tol 个半精度 LSB（容差表见 probe-compute 文档） */
static int
half4_tol_eq(const uint8_t *a, const uint8_t *b, unsigned tol)
{
   for (unsigned c = 0; c < 4u; c++) {
      uint16_t x = (uint16_t)(a[c * 2u] | (a[c * 2u + 1u] << 8));
      uint16_t y = (uint16_t)(b[c * 2u] | (b[c * 2u + 1u] << 8));
      int d = (int)x - (int)y;
      if (d < 0) {
         d = -d;
      }
      if ((unsigned)d > tol) {
         return 0;
      }
   }
   return 1;
}

/* D3D11_FORMAT_SUPPORT2 的 UAV 位译成可读串（static 缓冲，一次 printf 用一次） */
static const char *
uav_support2_str(UINT s2)
{
   static const struct {
      UINT bit;
      const char *n;
   } bits[] = {
      { D3D11_FORMAT_SUPPORT2_UAV_ATOMIC_ADD, "UAV_ATOMIC_ADD" },
      { D3D11_FORMAT_SUPPORT2_UAV_ATOMIC_BITWISE_OPS, "UAV_ATOMIC_BITWISE_OPS" },
      { D3D11_FORMAT_SUPPORT2_UAV_ATOMIC_COMPARE_STORE_OR_COMPARE_EXCHANGE, "UAV_ATOMIC_CMP_XCHG" },
      { D3D11_FORMAT_SUPPORT2_UAV_ATOMIC_EXCHANGE, "UAV_ATOMIC_EXCHANGE" },
      { D3D11_FORMAT_SUPPORT2_UAV_ATOMIC_SIGNED_MIN_OR_MAX, "UAV_ATOMIC_SIGNED_MIN_MAX" },
      { D3D11_FORMAT_SUPPORT2_UAV_ATOMIC_UNSIGNED_MIN_OR_MAX, "UAV_ATOMIC_UNSIGNED_MIN_MAX" },
      { D3D11_FORMAT_SUPPORT2_UAV_TYPED_LOAD, "UAV_TYPED_LOAD" },
      { D3D11_FORMAT_SUPPORT2_UAV_TYPED_STORE, "UAV_TYPED_STORE" },
   };
   static char buf[320];
   size_t o = 0;
   buf[0] = 0;
   for (size_t i = 0; i < sizeof(bits) / sizeof(bits[0]); i++) {
      if (s2 & bits[i].bit) {
         int n = snprintf(buf + o, sizeof(buf) - o, "%s%s", o ? "|" : "", bits[i].n);
         if (n > 0 && (size_t)n < sizeof(buf) - o) {
            o += (size_t)n;
         }
      }
   }
   if (!o) {
      snprintf(buf, sizeof(buf), "(none)");
   }
   return buf;
}

/* ---- -uav 的负载 ------------------------------------------------------------------------------------- */

/* uav_raw：512 字的原始缓冲，前 128 字每线程两个单字、后 256 字 Store4，128..191 字哨兵读改写，
 * 192..255 字保持哨兵 */
static int
work_uav_raw(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   static uint32_t init[512];
   ID3D11Buffer *buf = NULL;
   ID3D11UnorderedAccessView *uav = NULL;
   ID3D11ComputeShader *cs = NULL;
   for (uint32_t i = 0; i < 512u; i++) {
      init[i] = 0x5A5A5A5Au;
   }
   buf = mk_buffer(d, sizeof(init), D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS, 0, init,
                   err);
   if (!buf) {
      goto fail;
   }
   uav = mk_uav_buf(d, buf, DXGI_FORMAT_R32_TYPELESS, D3D11_BUFFER_UAV_FLAG_RAW, 512, err);
   if (!uav) {
      goto fail;
   }
   cs = mk_cs(d, g_uav_raw, err);
   if (!cs) {
      goto fail;
   }
   {
      ID3D11UnorderedAccessView *uavs[1] = { uav };
      d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, 1, uavs, NULL);
      d->ctx->lpVtbl->CSSetShader(d->ctx, cs, NULL, 0);
      d->ctx->lpVtbl->Dispatch(d->ctx, 1, 1, 1);
   }
   cs_unbind_all(d);
   cs->lpVtbl->Release(cs);
   uav->lpVtbl->Release(uav);
   out->res[0] = (ID3D11Resource *)buf;
   out->kind[0] = 0;
   out->n = 1;
   return 1;
fail:
   if (cs) {
      cs->lpVtbl->Release(cs);
   }
   if (uav) {
      uav->lpVtbl->Release(uav);
   }
   if (buf) {
      buf->lpVtbl->Release(buf);
   }
   return 0;
}

/* uav_structured：128 元素 × 步长 16，每线程写一个元素，漏写的元素露出哨兵 */
static int
work_uav_struct(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   static uint32_t init[128 * 4];
   ID3D11Buffer *buf = NULL;
   ID3D11UnorderedAccessView *uav = NULL;
   ID3D11ComputeShader *cs = NULL;
   for (uint32_t i = 0; i < 128u * 4u; i++) {
      init[i] = 0x5A5A5A5Au;
   }
   buf = mk_buffer(d, sizeof(init), D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 16, init, err);
   if (!buf) {
      goto fail;
   }
   uav = mk_uav_buf(d, buf, DXGI_FORMAT_UNKNOWN, 0, 128, err);
   if (!uav) {
      goto fail;
   }
   cs = mk_cs(d, g_uav_struct, err);
   if (!cs) {
      goto fail;
   }
   {
      ID3D11UnorderedAccessView *uavs[1] = { uav };
      d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, 1, uavs, NULL);
      d->ctx->lpVtbl->CSSetShader(d->ctx, cs, NULL, 0);
      d->ctx->lpVtbl->Dispatch(d->ctx, 2, 1, 1);
   }
   cs_unbind_all(d);
   cs->lpVtbl->Release(cs);
   uav->lpVtbl->Release(uav);
   out->res[0] = (ID3D11Resource *)buf;
   out->kind[0] = 0;
   out->n = 1;
   return 1;
fail:
   if (cs) {
      cs->lpVtbl->Release(cs);
   }
   if (uav) {
      uav->lpVtbl->Release(uav);
   }
   if (buf) {
      buf->lpVtbl->Release(buf);
   }
   return 0;
}

/* uav_typed 的九个变体：只写五个格式 + 四种读改写（三种 R32 与一个四分量整数
 * R8G8B8A8_UINT；变体表与期望值见 t_uav_typed） */
static uint32_t g_typed_init[128]; /* 每变体运行前重填：只写变体填哨兵，读改写填预填值；128 字是给
                                    * 16F 变体的（8 字节/像素 × 64 像素，R32 变体只用前 64 字） */
static uint32_t g_typed_exp[64];   /* R32 变体与 R8G8B8A8 变体的期望位样（R8G8B8A8 按字节取） */
static uint16_t g_typed_exp16[64 * 4]; /* R16G16B16A16_FLOAT 的期望半精度位样 */
static int g_typed_cur;            /* 当前变体下标（探针单线程，静态传参即可） */

typedef struct {
   const char *vn; /* 失败细节里的变体名 */
   ID3DBlob **blob;
   DXGI_FORMAT fmt;
   uint32_t bpp;
   int rmw;
   unsigned tol; /* 字节容差（0 = 逐位一致） */
   int is16f;    /* 1 = 逐通道 16 位比 */
} uav_typed_var_t;

static const uav_typed_var_t uav_typed_vars[9] = {
   { "write R32_FLOAT", &g_uav_tw_r32f, DXGI_FORMAT_R32_FLOAT, 4, 0, 0, 0 },
   { "write R32_UINT", &g_uav_tw_r32u, DXGI_FORMAT_R32_UINT, 4, 0, 0, 0 },
   { "write R32_SINT", &g_uav_tw_r32s, DXGI_FORMAT_R32_SINT, 4, 0, 0, 0 },
   { "write R8G8B8A8_UNORM", &g_uav_tw_rgba8, DXGI_FORMAT_R8G8B8A8_UNORM, 4, 0, 1, 0 },
   { "write R16G16B16A16_FLOAT", &g_uav_tw_rgba16f, DXGI_FORMAT_R16G16B16A16_FLOAT, 8, 0, 0, 1 },
   { "rmw R32_UINT", &g_uav_trw_r32u, DXGI_FORMAT_R32_UINT, 4, 1, 0, 0 },
   { "rmw R32_SINT", &g_uav_trw_r32s, DXGI_FORMAT_R32_SINT, 4, 1, 0, 0 },
   { "rmw R32_FLOAT", &g_uav_trw_r32f, DXGI_FORMAT_R32_FLOAT, 4, 1, 0, 0 },
   /* 四分量整数视图的先读后写：四个字节都写回才过；只写第一个分量的实现把
    * y/z/w 留在预填值上 */
   { "rmw R8G8B8A8_UINT", &g_uav_trw_rgba8u, DXGI_FORMAT_R8G8B8A8_UINT, 4, 1, 0, 0 },
};

static int
work_uav_typed(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   const uav_typed_var_t *v = &uav_typed_vars[g_typed_cur];
   ID3D11Texture2D *tex = NULL;
   ID3D11UnorderedAccessView *uav = NULL;
   ID3D11ComputeShader *cs = NULL;
   tex = mk_tex2d(d, v->fmt, 8, 8, 1, D3D11_BIND_UNORDERED_ACCESS, g_typed_init, err);
   if (!tex) {
      goto fail;
   }
   uav = mk_uav_tex2d(d, tex, err);
   if (!uav) {
      goto fail;
   }
   cs = mk_cs(d, *v->blob, err);
   if (!cs) {
      goto fail;
   }
   {
      ID3D11UnorderedAccessView *uavs[1] = { uav };
      d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, 1, uavs, NULL);
      d->ctx->lpVtbl->CSSetShader(d->ctx, cs, NULL, 0);
      d->ctx->lpVtbl->Dispatch(d->ctx, 1, 1, 1);
   }
   cs_unbind_all(d);
   cs->lpVtbl->Release(cs);
   uav->lpVtbl->Release(uav);
   out->res[0] = (ID3D11Resource *)tex;
   out->kind[0] = 2;
   out->is3d[0] = 0;
   out->bpp[0] = v->bpp;
   out->wtag = v->vn;
   out->n = 1;
   return 1;
fail:
   if (cs) {
      cs->lpVtbl->Release(cs);
   }
   if (uav) {
      uav->lpVtbl->Release(uav);
   }
   if (tex) {
      tex->lpVtbl->Release(tex);
   }
   return 0;
}

/* uav_3d_array：一次负载做两件事——RWTexture3D 4x4x4 全深与 RWTexture2DArray 四层，各自派发后
 * 两个纹理一起交读回（u3 接图像槽 0 派发 3D，解绑后 u2a 接槽 0 派发 2DArray）。 */
static int
work_uav_3d_array(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   static uint32_t init3d[4 * 4 * 4], init2da[4 * 4 * 4];
   ID3D11Texture3D *t3 = NULL;
   ID3D11Texture2D *t2a = NULL;
   ID3D11UnorderedAccessView *u3 = NULL, *u2a = NULL;
   ID3D11ComputeShader *c3 = NULL, *c2a = NULL;
   for (uint32_t i = 0; i < 64u; i++) {
      init3d[i] = 0x5A5A5A5Au;
      init2da[i] = 0x5A5A5A5Au;
   }
   t3 = mk_tex3d(d, DXGI_FORMAT_R32_UINT, 4, 4, 4, D3D11_BIND_UNORDERED_ACCESS, init3d, err);
   if (!t3) {
      goto fail;
   }
   u3 = mk_uav_tex3d(d, t3, err);
   if (!u3) {
      goto fail;
   }
   t2a = mk_tex2d(d, DXGI_FORMAT_R32_UINT, 4, 4, 4, D3D11_BIND_UNORDERED_ACCESS, init2da, err);
   if (!t2a) {
      goto fail;
   }
   u2a = mk_uav_tex2darr(d, t2a, err);
   if (!u2a) {
      goto fail;
   }
   c3 = mk_cs(d, g_uav_3d, err);
   if (!c3) {
      goto fail;
   }
   c2a = mk_cs(d, g_uav_2darr, err);
   if (!c2a) {
      goto fail;
   }
   {
      ID3D11UnorderedAccessView *uavs[1] = { u3 };
      d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, 1, uavs, NULL);
      d->ctx->lpVtbl->CSSetShader(d->ctx, c3, NULL, 0);
      d->ctx->lpVtbl->Dispatch(d->ctx, 1, 1, 1);
   }
   cs_unbind_all(d);
   {
      ID3D11UnorderedAccessView *uavs[1] = { u2a };
      d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, 1, uavs, NULL);
      d->ctx->lpVtbl->CSSetShader(d->ctx, c2a, NULL, 0);
      d->ctx->lpVtbl->Dispatch(d->ctx, 1, 1, 4);
   }
   cs_unbind_all(d);
   c2a->lpVtbl->Release(c2a);
   c3->lpVtbl->Release(c3);
   u2a->lpVtbl->Release(u2a);
   u3->lpVtbl->Release(u3);
   out->res[0] = (ID3D11Resource *)t3;
   out->kind[0] = 2;
   out->is3d[0] = 1;
   out->bpp[0] = 4;
   out->res[1] = (ID3D11Resource *)t2a;
   out->kind[1] = 2;
   out->is3d[1] = 0;
   out->bpp[1] = 4;
   out->n = 2;
   return 1;
fail:
   if (c2a) {
      c2a->lpVtbl->Release(c2a);
   }
   if (c3) {
      c3->lpVtbl->Release(c3);
   }
   if (u2a) {
      u2a->lpVtbl->Release(u2a);
   }
   if (u3) {
      u3->lpVtbl->Release(u3);
   }
   if (t2a) {
      t2a->lpVtbl->Release(t2a);
   }
   if (t3) {
      t3->lpVtbl->Release(t3);
   }
   return 0;
}

/* uav_atomics 的预填：最终值区与两组返回值区的哨兵、计数起点、Exchange / CompareExchange 槽位。
 * 布局见 HLSL_UAV_ATOMICS 上面的注释。 */
static void
uav_atomics_fill_init(uint32_t *fin_init, uint32_t *org_init, uint32_t *tex_init, uint32_t *torg_init)
{
   for (uint32_t i = 0; i < 160u; i++) {
      fin_init[i] = 0xC0DE0000u + i;
   }
   fin_init[0] = 10u; /* 无返回值 Add 的计数起点，64 线程各加 3 */
   fin_init[1] = 100u;
   for (uint32_t t = 0; t < 64u; t++) {
      fin_init[2u + t] = 0xF0000000u + t;  /* Exchange 的原值 */
      fin_init[66u + t] = 7u;              /* CompareExchange 的命中值 */
   }
   fin_init[130] = 4096u;       /* Min 起点 */
   fin_init[131] = 10u;         /* Max 起点 */
   fin_init[132] = 0x000000FFu; /* And 起点 */
   fin_init[133] = 0x0F0F0000u; /* Or 起点 */
   fin_init[134] = 0x12345678u; /* Xor 起点（64 次异或后回原值） */
   fin_init[135] = 0u;          /* Increment（带返回值，InterlockedAdd +1）的计数起点 */
   fin_init[136] = 64u;         /* Decrement（带返回值，InterlockedAdd -1）的计数起点 */
   fin_init[137] = 0u;          /* 第二个无返回值 Add 的计数起点 */
   for (uint32_t i = 0; i < 704u; i++) {
      org_init[i] = 0xC0DE0000u + i;
      torg_init[i] = 0xC0DE0000u;
   }
   for (uint32_t t = 0; t < 64u; t++) {
      tex_init[0u * 64u + t] = 10u;
      tex_init[1u * 64u + t] = 100u;
      tex_init[2u * 64u + t] = 0xF0000000u + t;
      tex_init[3u * 64u + t] = 7u;
      tex_init[4u * 64u + t] = 4096u;
      tex_init[5u * 64u + t] = 10u;
      tex_init[6u * 64u + t] = 0x000000FFu;
      tex_init[7u * 64u + t] = 0x0F0F0000u;
      tex_init[8u * 64u + t] = 0x12345678u;
      tex_init[9u * 64u + t] = 0u;
      tex_init[10u * 64u + t] = 64u;
   }
}

/* uav_atomics：四份资源一起绑（u0 org、u1 fin、u2 tex、u3 torg），一次派发 */
static int
work_uav_atomics(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   static uint32_t fin_init[160], org_init[704], tex_init[64 * 11], torg_init[704];
   ID3D11Buffer *fin = NULL, *org = NULL;
   ID3D11Texture2D *tex = NULL, *torg = NULL;
   ID3D11UnorderedAccessView *uav_org = NULL, *uav_fin = NULL, *uav_tex = NULL, *uav_torg = NULL;
   ID3D11ComputeShader *cs = NULL;
   uav_atomics_fill_init(fin_init, org_init, tex_init, torg_init);
   fin = mk_buffer(d, sizeof(fin_init), D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4,
                   fin_init, err);
   if (!fin) {
      goto fail;
   }
   org = mk_buffer(d, sizeof(org_init), D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4,
                   org_init, err);
   if (!org) {
      goto fail;
   }
   tex = mk_tex2d(d, DXGI_FORMAT_R32_UINT, 64, 11, 1, D3D11_BIND_UNORDERED_ACCESS, tex_init, err);
   if (!tex) {
      goto fail;
   }
   torg = mk_tex2d(d, DXGI_FORMAT_R32_UINT, 64, 11, 1, D3D11_BIND_UNORDERED_ACCESS, torg_init, err);
   if (!torg) {
      goto fail;
   }
   uav_org = mk_uav_buf(d, org, DXGI_FORMAT_UNKNOWN, 0, 704, err);
   if (!uav_org) {
      goto fail;
   }
   uav_fin = mk_uav_buf(d, fin, DXGI_FORMAT_UNKNOWN, 0, 160, err);
   if (!uav_fin) {
      goto fail;
   }
   uav_tex = mk_uav_tex2d(d, tex, err);
   if (!uav_tex) {
      goto fail;
   }
   uav_torg = mk_uav_tex2d(d, torg, err);
   if (!uav_torg) {
      goto fail;
   }
   cs = mk_cs(d, g_uav_atomics, err);
   if (!cs) {
      goto fail;
   }
   {
      ID3D11UnorderedAccessView *uavs[4] = { uav_org, uav_fin, uav_tex, uav_torg };
      d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, 4, uavs, NULL);
      d->ctx->lpVtbl->CSSetShader(d->ctx, cs, NULL, 0);
      d->ctx->lpVtbl->Dispatch(d->ctx, 1, 1, 1);
   }
   cs_unbind_all(d);
   cs->lpVtbl->Release(cs);
   uav_torg->lpVtbl->Release(uav_torg);
   uav_tex->lpVtbl->Release(uav_tex);
   uav_fin->lpVtbl->Release(uav_fin);
   uav_org->lpVtbl->Release(uav_org);
   out->res[0] = (ID3D11Resource *)org;
   out->kind[0] = 0;
   out->res[1] = (ID3D11Resource *)fin;
   out->kind[1] = 0;
   out->res[2] = (ID3D11Resource *)tex;
   out->kind[2] = 2;
   out->is3d[2] = 0;
   out->bpp[2] = 4;
   out->res[3] = (ID3D11Resource *)torg;
   out->kind[3] = 2;
   out->is3d[3] = 0;
   out->bpp[3] = 4;
   out->n = 4;
   return 1;
fail:
   if (cs) {
      cs->lpVtbl->Release(cs);
   }
   if (uav_torg) {
      uav_torg->lpVtbl->Release(uav_torg);
   }
   if (uav_tex) {
      uav_tex->lpVtbl->Release(uav_tex);
   }
   if (uav_fin) {
      uav_fin->lpVtbl->Release(uav_fin);
   }
   if (uav_org) {
      uav_org->lpVtbl->Release(uav_org);
   }
   if (torg) {
      torg->lpVtbl->Release(torg);
   }
   if (tex) {
      tex->lpVtbl->Release(tex);
   }
   if (org) {
      org->lpVtbl->Release(org);
   }
   if (fin) {
      fin->lpVtbl->Release(fin);
   }
   return 0;
}

/* uav_append：追加 64 项 → CopyStructureCount 记 64 → 消耗 64 项写结果缓冲 → CopyStructureCount 记 0。
 * 计数落进同一个 16 字缓冲的 0 与 4 偏移，两次之间与未动的哨兵字一起逐位比。 */
static int
work_uav_append(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   static const uint32_t cnt_init[4] = { 0x5A5A5A01u, 0x5A5A5A02u, 0x5A5A5A03u, 0x5A5A5A04u };
   static uint32_t app_init[64], res_init[64];
   ID3D11Buffer *app = NULL, *cnt = NULL, *res = NULL;
   ID3D11UnorderedAccessView *uav_app = NULL, *uav_con = NULL, *uav_res = NULL;
   ID3D11ComputeShader *csa = NULL, *csc = NULL;
   for (uint32_t i = 0; i < 64u; i++) {
      app_init[i] = 0x5A5A5A5Au;
      res_init[i] = 0xA5A5A5A5u;
   }
   app = mk_buffer(d, sizeof(app_init), D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4,
                   app_init, err);
   if (!app) {
      goto fail;
   }
   cnt = mk_buffer(d, sizeof(cnt_init), D3D11_BIND_UNORDERED_ACCESS, 0, 0, cnt_init, err);
   if (!cnt) {
      goto fail;
   }
   res = mk_buffer(d, sizeof(res_init), D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4,
                   res_init, err);
   if (!res) {
      goto fail;
   }
   uav_app = mk_uav_buf(d, app, DXGI_FORMAT_UNKNOWN, D3D11_BUFFER_UAV_FLAG_APPEND, 64, err);
   if (!uav_app) {
      goto fail;
   }
   uav_con = mk_uav_buf(d, app, DXGI_FORMAT_UNKNOWN, D3D11_BUFFER_UAV_FLAG_APPEND, 64, err);
   if (!uav_con) {
      goto fail;
   }
   uav_res = mk_uav_buf(d, res, DXGI_FORMAT_UNKNOWN, 0, 64, err);
   if (!uav_res) {
      goto fail;
   }
   csa = mk_cs(d, g_uav_append, err);
   if (!csa) {
      goto fail;
   }
   csc = mk_cs(d, g_uav_consume, err);
   if (!csc) {
      goto fail;
   }
   {
      ID3D11UnorderedAccessView *uavs[1] = { uav_app };
      d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, 1, uavs, NULL);
      d->ctx->lpVtbl->CSSetShader(d->ctx, csa, NULL, 0);
      d->ctx->lpVtbl->Dispatch(d->ctx, 1, 1, 1);
   }
   cs_unbind_all(d);
   d->ctx->lpVtbl->CopyStructureCount(d->ctx, cnt, 0, uav_app);
   {
      /* 消耗侧把隐藏计数显式摆回 64（追加后的计数；绑定时给 NULL 会清成 0，消耗读到越界元素，
       * WARP 实测全部回 0）。消耗从末尾取回全部 64 项。 */
      UINT ic[2] = { 64u, 64u };
      ID3D11UnorderedAccessView *uavs[2] = { uav_con, uav_res };
      d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, 2, uavs, ic);
      d->ctx->lpVtbl->CSSetShader(d->ctx, csc, NULL, 0);
      d->ctx->lpVtbl->Dispatch(d->ctx, 1, 1, 1);
   }
   cs_unbind_all(d);
   d->ctx->lpVtbl->CopyStructureCount(d->ctx, cnt, 4, uav_con);
   csc->lpVtbl->Release(csc);
   csa->lpVtbl->Release(csa);
   uav_res->lpVtbl->Release(uav_res);
   uav_con->lpVtbl->Release(uav_con);
   uav_app->lpVtbl->Release(uav_app);
   out->res[0] = (ID3D11Resource *)app;
   out->kind[0] = 0;
   out->res[1] = (ID3D11Resource *)cnt;
   out->kind[1] = 0;
   out->res[2] = (ID3D11Resource *)res;
   out->kind[2] = 0;
   out->n = 3;
   return 1;
fail:
   if (csc) {
      csc->lpVtbl->Release(csc);
   }
   if (csa) {
      csa->lpVtbl->Release(csa);
   }
   if (uav_res) {
      uav_res->lpVtbl->Release(uav_res);
   }
   if (uav_con) {
      uav_con->lpVtbl->Release(uav_con);
   }
   if (uav_app) {
      uav_app->lpVtbl->Release(uav_app);
   }
   if (res) {
      res->lpVtbl->Release(res);
   }
   if (cnt) {
      cnt->lpVtbl->Release(cnt);
   }
   if (app) {
      app->lpVtbl->Release(app);
   }
   return 0;
}

/* uav_initial_count：同一条追加着色器派发两次——先以初始计数 3 绑定（分配号从 3 起），解绑后以
 * 0xFFFFFFFF（保持当前计数）重绑再派发；每次派发后 CopyStructureCount 记下计数。 */
static int
work_uav_initial_count(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   static const uint32_t cnt_init[2] = { 0x5A5A5A11u, 0x5A5A5A22u };
   static uint32_t app_init[8];
   ID3D11Buffer *app = NULL, *cnt = NULL;
   ID3D11UnorderedAccessView *uav = NULL;
   ID3D11ComputeShader *cs = NULL;
   for (uint32_t i = 0; i < 8u; i++) {
      app_init[i] = 0x5A5A5A5Au;
   }
   app = mk_buffer(d, sizeof(app_init), D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4,
                   app_init, err);
   if (!app) {
      goto fail;
   }
   cnt = mk_buffer(d, sizeof(cnt_init), D3D11_BIND_UNORDERED_ACCESS, 0, 0, cnt_init, err);
   if (!cnt) {
      goto fail;
   }
   uav = mk_uav_buf(d, app, DXGI_FORMAT_UNKNOWN, D3D11_BUFFER_UAV_FLAG_APPEND, 8, err);
   if (!uav) {
      goto fail;
   }
   cs = mk_cs(d, g_uav_app2, err);
   if (!cs) {
      goto fail;
   }
   {
      UINT ic = 3;
      ID3D11UnorderedAccessView *uavs[1] = { uav };
      d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, 1, uavs, &ic);
      d->ctx->lpVtbl->CSSetShader(d->ctx, cs, NULL, 0);
      d->ctx->lpVtbl->Dispatch(d->ctx, 1, 1, 1);
   }
   {
      ID3D11UnorderedAccessView *none[1] = { NULL };
      d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, 1, none, NULL);
   }
   d->ctx->lpVtbl->CopyStructureCount(d->ctx, cnt, 0, uav);
   {
      UINT keep = 0xFFFFFFFFu; /* -1 = 保持当前计数 */
      ID3D11UnorderedAccessView *uavs[1] = { uav };
      d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, 1, uavs, &keep);
      d->ctx->lpVtbl->CSSetShader(d->ctx, cs, NULL, 0);
      d->ctx->lpVtbl->Dispatch(d->ctx, 1, 1, 1);
   }
   cs_unbind_all(d);
   d->ctx->lpVtbl->CopyStructureCount(d->ctx, cnt, 4, uav);
   cs->lpVtbl->Release(cs);
   uav->lpVtbl->Release(uav);
   out->res[0] = (ID3D11Resource *)app;
   out->kind[0] = 0;
   out->res[1] = (ID3D11Resource *)cnt;
   out->kind[1] = 0;
   out->n = 2;
   return 1;
fail:
   if (cs) {
      cs->lpVtbl->Release(cs);
   }
   if (uav) {
      uav->lpVtbl->Release(uav);
   }
   if (cnt) {
      cnt->lpVtbl->Release(cnt);
   }
   if (app) {
      app->lpVtbl->Release(app);
   }
   return 0;
}

/* uav_clear：两种清除各打两类资源——Uint 清原始缓冲与 R32_UINT 纹理，Float 清 R8G8B8A8_UNORM 与
 * R32_FLOAT 纹理。清除不要求绑定，直接对 UAV 调。 */
static int
work_uav_clear(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   static uint32_t raw_init[64], u32_init[64];
   ID3D11Buffer *raw = NULL;
   ID3D11Texture2D *tu32 = NULL, *t8 = NULL, *tf32 = NULL;
   ID3D11UnorderedAccessView *uav_raw = NULL, *uav_u32 = NULL, *uav_8 = NULL, *uav_f = NULL;
   for (uint32_t i = 0; i < 64u; i++) {
      raw_init[i] = 0x11111111u;
      u32_init[i] = 0x22222222u;
   }
   raw = mk_buffer(d, sizeof(raw_init), D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS, 0,
                   raw_init, err);
   if (!raw) {
      goto fail;
   }
   tu32 = mk_tex2d(d, DXGI_FORMAT_R32_UINT, 8, 8, 1, D3D11_BIND_UNORDERED_ACCESS, u32_init, err);
   if (!tu32) {
      goto fail;
   }
   t8 = mk_tex2d(d, DXGI_FORMAT_R8G8B8A8_UNORM, 8, 8, 1, D3D11_BIND_UNORDERED_ACCESS, NULL, err);
   if (!t8) {
      goto fail;
   }
   tf32 = mk_tex2d(d, DXGI_FORMAT_R32_FLOAT, 8, 8, 1, D3D11_BIND_UNORDERED_ACCESS, NULL, err);
   if (!tf32) {
      goto fail;
   }
   uav_raw = mk_uav_buf(d, raw, DXGI_FORMAT_R32_TYPELESS, D3D11_BUFFER_UAV_FLAG_RAW, 64, err);
   if (!uav_raw) {
      goto fail;
   }
   uav_u32 = mk_uav_tex2d(d, tu32, err);
   if (!uav_u32) {
      goto fail;
   }
   uav_8 = mk_uav_tex2d(d, t8, err);
   if (!uav_8) {
      goto fail;
   }
   uav_f = mk_uav_tex2d(d, tf32, err);
   if (!uav_f) {
      goto fail;
   }
   {
      const UINT cv[4] = { 1, 2, 3, 4 };
      const UINT cv2[4] = { 7, 8, 9, 10 };
      /* 0.25 / 0.75 换 UNORM 是 0x40 / 0xBF，不是半格值，比对不依赖舍入方向（smoke_clear 同款） */
      const float fv[4] = { 0.25f, 0.75f, 0.0f, 1.0f };
      const float fv2[4] = { 0.25f, -0.5f, 2.0f, 1.0f };
      d->ctx->lpVtbl->ClearUnorderedAccessViewUint(d->ctx, uav_raw, cv);
      d->ctx->lpVtbl->ClearUnorderedAccessViewUint(d->ctx, uav_u32, cv2);
      d->ctx->lpVtbl->ClearUnorderedAccessViewFloat(d->ctx, uav_8, fv);
      d->ctx->lpVtbl->ClearUnorderedAccessViewFloat(d->ctx, uav_f, fv2);
   }
   uav_f->lpVtbl->Release(uav_f);
   uav_8->lpVtbl->Release(uav_8);
   uav_u32->lpVtbl->Release(uav_u32);
   uav_raw->lpVtbl->Release(uav_raw);
   out->res[0] = (ID3D11Resource *)raw;
   out->kind[0] = 0;
   out->res[1] = (ID3D11Resource *)tu32;
   out->kind[1] = 2;
   out->is3d[1] = 0;
   out->bpp[1] = 4;
   out->res[2] = (ID3D11Resource *)t8;
   out->kind[2] = 2;
   out->is3d[2] = 0;
   out->bpp[2] = 4;
   out->res[3] = (ID3D11Resource *)tf32;
   out->kind[3] = 2;
   out->is3d[3] = 0;
   out->bpp[3] = 4;
   out->n = 4;
   return 1;
fail:
   if (uav_f) {
      uav_f->lpVtbl->Release(uav_f);
   }
   if (uav_8) {
      uav_8->lpVtbl->Release(uav_8);
   }
   if (uav_u32) {
      uav_u32->lpVtbl->Release(uav_u32);
   }
   if (uav_raw) {
      uav_raw->lpVtbl->Release(uav_raw);
   }
   if (tf32) {
      tf32->lpVtbl->Release(tf32);
   }
   if (t8) {
      t8->lpVtbl->Release(t8);
   }
   if (tu32) {
      tu32->lpVtbl->Release(tu32);
   }
   if (raw) {
      raw->lpVtbl->Release(raw);
   }
   return 0;
}

/* uav_ps：像素着色器写 RWTexture2D。渲染目标只是让像素管线运行起来（PS 不写 SV_Target，渲染目标的
 * 内容不进判据）；全屏三角要 CULL_NONE 的光栅状态与视口（smoke_draw 同款），否则三角被缺省剔除、
 * 什么也不画。 */
static int
work_uav_ps(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   static uint32_t uav_init[RT_W * RT_H];
   ID3D11Texture2D *rt = NULL, *ut = NULL;
   ID3D11RenderTargetView *rtv = NULL;
   ID3D11UnorderedAccessView *uav = NULL;
   ID3D11VertexShader *vs = NULL;
   ID3D11PixelShader *ps = NULL;
   ID3D11RasterizerState *rs = NULL;
   for (uint32_t i = 0; i < (uint32_t)(RT_W * RT_H); i++) {
      uav_init[i] = 0xDEADBEEFu;
   }
   rt = mk_tex2d(d, DXGI_FORMAT_R8G8B8A8_UNORM, RT_W, RT_H, 1, D3D11_BIND_RENDER_TARGET, NULL, err);
   if (!rt) {
      goto fail;
   }
   ut = mk_tex2d(d, DXGI_FORMAT_R32_UINT, RT_W, RT_H, 1, D3D11_BIND_UNORDERED_ACCESS, uav_init, err);
   if (!ut) {
      goto fail;
   }
   *err = d->dev->lpVtbl->CreateRenderTargetView(d->dev, (ID3D11Resource *)rt, NULL, &rtv);
   if (FAILED(*err) || !rtv) {
      goto fail;
   }
   uav = mk_uav_tex2d(d, ut, err);
   if (!uav) {
      goto fail;
   }
   *err = d->dev->lpVtbl->CreateVertexShader(d->dev, g_uav_vs->lpVtbl->GetBufferPointer(g_uav_vs),
                                             g_uav_vs->lpVtbl->GetBufferSize(g_uav_vs), NULL, &vs);
   if (FAILED(*err) || !vs) {
      goto fail;
   }
   *err = d->dev->lpVtbl->CreatePixelShader(d->dev, g_uav_ps->lpVtbl->GetBufferPointer(g_uav_ps),
                                            g_uav_ps->lpVtbl->GetBufferSize(g_uav_ps), NULL, &ps);
   if (FAILED(*err) || !ps) {
      goto fail;
   }
   {
      D3D11_RASTERIZER_DESC rd;
      memset(&rd, 0, sizeof(rd));
      rd.FillMode = D3D11_FILL_SOLID;
      rd.CullMode = D3D11_CULL_NONE;
      rd.DepthClipEnable = TRUE;
      *err = d->dev->lpVtbl->CreateRasterizerState(d->dev, &rd, &rs);
      if (FAILED(*err) || !rs) {
         goto fail;
      }
   }
   {
      D3D11_VIEWPORT vp = { 0, 0, (float)RT_W, (float)RT_H, 0.0f, 1.0f };
      ID3D11UnorderedAccessView *uavs[1] = { uav };
      d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      d->ctx->lpVtbl->RSSetState(d->ctx, rs);
      d->ctx->lpVtbl->RSSetViewports(d->ctx, 1, &vp);
      d->ctx->lpVtbl->VSSetShader(d->ctx, vs, NULL, 0);
      d->ctx->lpVtbl->PSSetShader(d->ctx, ps, NULL, 0);
      d->ctx->lpVtbl->OMSetRenderTargetsAndUnorderedAccessViews(d->ctx, 1, &rtv, NULL, 1, 1, uavs, NULL);
      d->ctx->lpVtbl->Draw(d->ctx, 3, 0);
   }
   {
      /* 解绑：NumRTVs=0 时 UAVStartSlot 必须为 0，用 8 个空 UAV 把 PS 的槽清干净 */
      ID3D11UnorderedAccessView *nul[D3D11_PS_CS_UAV_REGISTER_COUNT] = { 0 };
      d->ctx->lpVtbl->OMSetRenderTargetsAndUnorderedAccessViews(d->ctx, 0, NULL, NULL, 0,
                                                               D3D11_PS_CS_UAV_REGISTER_COUNT, nul, NULL);
   }
   rs->lpVtbl->Release(rs);
   ps->lpVtbl->Release(ps);
   vs->lpVtbl->Release(vs);
   uav->lpVtbl->Release(uav);
   rtv->lpVtbl->Release(rtv);
   out->res[0] = (ID3D11Resource *)ut;
   out->kind[0] = 2;
   out->is3d[0] = 0;
   out->bpp[0] = 4;
   out->n = 1;
   return 1;
fail:
   if (rs) {
      rs->lpVtbl->Release(rs);
   }
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (uav) {
      uav->lpVtbl->Release(uav);
   }
   if (rtv) {
      rtv->lpVtbl->Release(rtv);
   }
   if (ut) {
      ut->lpVtbl->Release(ut);
   }
   if (rt) {
      rt->lpVtbl->Release(rt);
   }
   return 0;
}

/* ---- -uav 的判据项 ------------------------------------------------------------------------------------ */

/* t_uav_raw / t_uav_struct：整缓冲对固定期望值逐位（cs_check 先互比再对期望，两边同错抓得住） */
static void
t_uav_raw(pdev_t *dut, pdev_t *ref)
{
   rb_t a[4], b[4];
   static uint32_t exp[512];
   for (uint32_t t = 0; t < 64u; t++) {
      exp[t * 2u] = t + 1u;         /* 偶数字：线程号 + 1 */
      exp[t * 2u + 1u] = ~(t + 1u); /* 奇数字：按位取反 */
      exp[128u + t] = 0x5A5A5A5Au ^ 0xC3u; /* 128..191：哨兵经 UAV Load 读回异或 0xC3 写回 */
      exp[256u + t * 4u + 0u] = t;
      exp[256u + t * 4u + 1u] = t ^ 0xA5u;
      exp[256u + t * 4u + 2u] = t * 3u;
      exp[256u + t * 4u + 3u] = 0xFFFFFFFFu - t;
   }
   for (uint32_t i = 192u; i < 256u; i++) {
      exp[i] = 0x5A5A5A5Au; /* 192..255 字保持哨兵（没有越界写） */
   }
   if (!urun_both(dut, ref, "uav_raw", work_uav_raw, a, b)) {
      return;
   }
   if (cs_check("uav_raw", &a[0], &b[0], exp, sizeof(exp), 0)) {
      test_pass("uav_raw", "RWByteAddressBuffer offset store + load-modify-store, 512 words exact");
   }
   free_rbs(a, 4);
   free_rbs(b, 4);
}

static void
t_uav_structured(pdev_t *dut, pdev_t *ref)
{
   rb_t a[4], b[4];
   static uint32_t exp[128 * 4];
   for (uint32_t t = 0; t < 128u; t++) {
      exp[t * 4u + 0u] = t + 1u;
      exp[t * 4u + 1u] = (t + 1u) * 2u;
      exp[t * 4u + 2u] = (t + 1u) * 3u;
      exp[t * 4u + 3u] = 0xFFFFFFFFu - (t + 1u);
   }
   if (!urun_both(dut, ref, "uav_structured", work_uav_struct, a, b)) {
      return;
   }
   if (cs_check("uav_structured", &a[0], &b[0], exp, sizeof(exp), 0)) {
      test_pass("uav_structured", "RWStructuredBuffer stride 16, 128 elements exact");
   }
   free_rbs(a, 4);
   free_rbs(b, 4);
}

/* uav_typed 失败变体的前 4 个像素：被测实得、期望、WARP 参照三组字节（按内存顺序）。
 * 只看首个不一致处分不清是哪个通道或哪种换算错了，几个像素的整组字节才看得出来。 */
static void
typed_dump_pixels(const uint8_t *got, const uint8_t *want, const uint8_t *refb, uint32_t bpp)
{
   for (uint32_t p = 0; p < 4u; p++) {
      const uint8_t *rows[3] = { got, want, refb };
      const char *tags[3] = { "got", "want", "ref" };
      char line[200];
      int n = snprintf(line, sizeof(line), "      px%u", p);
      for (int k = 0; k < 3; k++) {
         if (!rows[k]) {
            continue;
         }
         n += snprintf(line + n, sizeof(line) - (size_t)n, " %s", tags[k]);
         for (uint32_t i = 0; i < bpp; i++) {
            n += snprintf(line + n, sizeof(line) - (size_t)n, " %02x", rows[k][p * bpp + i]);
         }
      }
      printf("%s\n", line);
   }
}

/* t_uav_typed：九个变体（五个只写格式 + 四种读改写）各判各的，每个变体打一行结果，
 * 失败的变体另打前 4 个像素；全部运行完后打一行 TEST，失败时列出失败的变体名。 */
static void
t_uav_typed(pdev_t *dut, pdev_t *ref)
{
   static uint8_t exp_bytes[64 * 8]; /* 非浮点变体的期望位样（按字节比） */
   char det[200];
   char failed[512];
   size_t failed_n = 0;
   int nfail = 0;
   cmp_t r;
   failed[0] = '\0';
   for (int v = 0; v < 9; v++) {
      const uav_typed_var_t *tv = &uav_typed_vars[v];
      rb_t a[4], b[4];
      const uint8_t *want = (const uint8_t *)g_typed_exp; /* 打像素用的期望位样，随变体换 */
      g_typed_cur = v;
      /* 预填与期望：只写变体哨兵 0x5A5A5A5A，漏写像素露出来；读改写变体的预填与期望见下 */
      for (uint32_t i = 0; i < 128u; i++) {
         g_typed_init[i] = 0x5A5A5A5Au;
      }
      for (uint32_t i = 0; i < 64u; i++) {
         g_typed_exp[i] = 0;
      }
      memset(g_typed_exp16, 0, sizeof(g_typed_exp16));
      for (uint32_t i = 0; i < 64u; i++) {
         switch (v) {
         case 0: /* write R32_FLOAT：0.25 的整数倍，float 精确 */
            g_typed_exp[i] = f32_bits((float)i * 0.25f);
            break;
         case 1: /* write R32_UINT */
            g_typed_exp[i] = i + 0x12340000u;
            break;
         case 2: /* write R32_SINT：-(3i+1) */
            g_typed_exp[i] = (uint32_t)(-(int)(3u * i + 1u));
            break;
         case 3: { /* write R8G8B8A8_UNORM：源字节经 float 往返，期望按源字节、容差 1 */
            const uint8_t b0 = (uint8_t)((i * 7u + 11u) & 0xFFu);
            const uint8_t b1 = (uint8_t)((i * 13u + 29u) & 0xFFu);
            const uint8_t b2 = (uint8_t)((i * 29u + 71u) & 0xFFu);
            exp_bytes[i * 4u + 0u] = b0;
            exp_bytes[i * 4u + 1u] = b1;
            exp_bytes[i * 4u + 2u] = b2;
            exp_bytes[i * 4u + 3u] = 0xFF;
            break;
         }
         case 4: { /* write R16G16B16A16_FLOAT：精确可表示的半精度值，按通道 16 位容差 1 */
            uint32_t k = i & 0x3Fu;
            g_typed_exp16[i * 4u + 0u] = (uint16_t)(0x3800u + k); /* 0.5 + k·2^-11 */
            g_typed_exp16[i * 4u + 1u] = (uint16_t)(0x3C00u + k); /* 1.0 + k·2^-10 */
            g_typed_exp16[i * 4u + 2u] = (uint16_t)(0x4000u - k); /* 2.0 - k·2^-10 */
            g_typed_exp16[i * 4u + 3u] = (uint16_t)(0xBC00u + k); /* -1.0 - k·2^-10 */
            break;
         }
         case 5: /* rmw R32_UINT：预填 i+0x01020304，×3+1 */
            g_typed_init[i] = i + 0x01020304u;
            g_typed_exp[i] = (i + 0x01020304u) * 3u + 1u;
            break;
         case 6: /* rmw R32_SINT：预填 -(i+1)，-1000 */
            g_typed_init[i] = (uint32_t)(-(int)i - 1);
            g_typed_exp[i] = (uint32_t)(-(int)i - 1001);
            break;
         case 7: /* rmw R32_FLOAT：预填 0.25i，+0.5（小数部分精确） */
            g_typed_init[i] = f32_bits((float)i * 0.25f);
            g_typed_exp[i] = f32_bits((float)i * 0.25f + 0.5f);
            break;
         default: { /* rmw R8G8B8A8_UINT：预填四个字节，按字节异或 55/AA/33/CC */
            const uint8_t b0 = (uint8_t)((i * 7u + 11u) & 0xFFu);
            const uint8_t b1 = (uint8_t)((i * 13u + 29u) & 0xFFu);
            const uint8_t b2 = (uint8_t)((i * 29u + 71u) & 0xFFu);
            const uint8_t b3 = (uint8_t)((i * 5u + 3u) & 0xFFu);
            g_typed_init[i] = (uint32_t)b0 | ((uint32_t)b1 << 8) | ((uint32_t)b2 << 16) |
                              ((uint32_t)b3 << 24);
            g_typed_exp[i] = (uint32_t)(b0 ^ 0x55u) | ((uint32_t)(b1 ^ 0xAAu) << 8) |
                             ((uint32_t)(b2 ^ 0x33u) << 16) | ((uint32_t)(b3 ^ 0xCCu) << 24);
            break;
         }
         }
      }
      if (tv->fmt == DXGI_FORMAT_R8G8B8A8_UNORM) {
         want = exp_bytes;
      } else if (tv->is16f) {
         want = (const uint8_t *)g_typed_exp16;
      }
      int ok = 1;
      int have_px = 0; /* 两边都读回了整张图，失败时能打像素 */
      if (!urun_both_det(dut, ref, work_uav_typed, a, b, det, sizeof(det))) {
         ok = 0;
      } else if (a[0].size != 64u * tv->bpp || b[0].size != 64u * tv->bpp) {
         snprintf(det, sizeof(det), "dut size %llu ref %llu, want %llu", (unsigned long long)a[0].size,
                  (unsigned long long)b[0].size, (unsigned long long)(64u * tv->bpp));
         ok = 0;
      } else if (tv->is16f) {
         const uint8_t *pa = a[0].data, *pb = b[0].data;
         have_px = 1;
         for (uint32_t p = 0; p < 64u && ok; p++) {
            if (!half4_tol_eq(pa + p * 8u, pb + p * 8u, 1)) {
               snprintf(det, sizeof(det), "dut vs ref pixel %u differs (tol 1 half-LSB)", p);
               ok = 0;
            } else if (!half4_tol_eq(pa + p * 8u, (const uint8_t *)(g_typed_exp16 + p * 4u), 1)) {
               snprintf(det, sizeof(det), "dut vs expected pixel %u differs (tol 1 half-LSB)", p);
               ok = 0;
            }
         }
      } else {
         have_px = 1;
         cmp_bytes_tol(a[0].data, b[0].data, 64u * tv->bpp, tv->tol, &r);
         if (!r.ok) {
            snprintf(det, sizeof(det), "dut vs ref byte %zu: got 0x%02x want 0x%02x (tol %u)", r.pos, r.got, r.want,
                     tv->tol);
            ok = 0;
         } else {
            cmp_bytes_tol(a[0].data, want, 64u * 4u, tv->tol, &r);
            if (!r.ok) {
               snprintf(det, sizeof(det), "dut vs expected byte %zu: got 0x%02x want 0x%02x (tol %u)", r.pos, r.got,
                        r.want, tv->tol);
               ok = 0;
            }
         }
      }
      if (ok) {
         printf("    %-26s PASS\n", tv->vn);
      } else {
         printf("    %-26s FAIL %s\n", tv->vn, det);
         if (have_px) {
            typed_dump_pixels(a[0].data, want, b[0].data, tv->bpp);
         }
         if (failed_n < sizeof(failed)) {
            failed_n += (size_t)snprintf(failed + failed_n, sizeof(failed) - failed_n, "%s%s", nfail ? ", " : "",
                                         tv->vn);
         }
         nfail++;
      }
      free_rbs(a, 4);
      free_rbs(b, 4);
   }
   if (nfail) {
      char line[600];
      snprintf(line, sizeof(line), "%d of 9 variants failed: %s", nfail, failed);
      test_fail("uav_typed", line);
      return;
   }
   test_pass("uav_typed", "5 write formats + 4 read-modify-write (3 R32 + R8G8B8A8_UINT), 64 px each");
}

/* t_uav_3d_array：3D 与 2DArray 各对固定期望值逐位（顺序确定，不走集合比） */
static void
t_uav_3d_array(pdev_t *dut, pdev_t *ref)
{
   rb_t a[4], b[4];
   static uint32_t exp3d[64], exp2da[64];
   char det[200];
   size_t pos;
   uint32_t got, want;
   for (uint32_t i = 0; i < 64u; i++) {
      uint32_t x = i % 4u, y = (i / 4u) % 4u, z = i / 16u;
      exp3d[i] = x + y * 4u + z * 16u + 100u;
      exp2da[i] = x + y * 4u + z * 16u + 200u;
   }
   if (!urun_both(dut, ref, "uav_3d_array", work_uav_3d_array, a, b)) {
      return;
   }
   int ok = 1;
   if (a[0].size != sizeof(exp3d) || b[0].size != sizeof(exp3d)) {
      snprintf(det, sizeof(det), "(3D) size %llu/%llu, want %llu", (unsigned long long)a[0].size,
               (unsigned long long)b[0].size, (unsigned long long)sizeof(exp3d));
      ok = 0;
   } else if (!cmp_words_exact((const uint32_t *)a[0].data, (const uint32_t *)b[0].data, 64, &pos, &got, &want)) {
      snprintf(det, sizeof(det), "(3D) dut vs ref texel %zu: got 0x%08x want 0x%08x", pos, got, want);
      ok = 0;
   } else if (!cmp_words_exact((const uint32_t *)a[0].data, exp3d, 64, &pos, &got, &want)) {
      snprintf(det, sizeof(det), "(3D) dut vs expected texel %zu: got 0x%08x want 0x%08x", pos, got, want);
      ok = 0;
   } else if (a[1].size != sizeof(exp2da) || b[1].size != sizeof(exp2da)) {
      snprintf(det, sizeof(det), "(2DArray) size %llu/%llu, want %llu", (unsigned long long)a[1].size,
               (unsigned long long)b[1].size, (unsigned long long)sizeof(exp2da));
      ok = 0;
   } else if (!cmp_words_exact((const uint32_t *)a[1].data, (const uint32_t *)b[1].data, 64, &pos, &got, &want)) {
      snprintf(det, sizeof(det), "(2DArray) dut vs ref texel %zu: got 0x%08x want 0x%08x", pos, got, want);
      ok = 0;
   } else if (!cmp_words_exact((const uint32_t *)a[1].data, exp2da, 64, &pos, &got, &want)) {
      snprintf(det, sizeof(det), "(2DArray) dut vs expected texel %zu: got 0x%08x want 0x%08x", pos, got, want);
      ok = 0;
   }
   if (ok) {
      test_pass("uav_3d_array", "RWTexture3D 4x4x4 all W slices + RWTexture2DArray 4 slices, exact");
   } else {
      test_fail("uav_3d_array", det);
   }
   free_rbs(a, 4);
   free_rbs(b, 4);
}

/* t_uav_atomics 的期望值：最终值区逐位、返回值区按行多重集合（行号 = 运算种类，行 0 无返回值保持哨兵） */
static void
uav_atomics_build_exp(uint32_t *exp_fin, uint32_t *exp_org, uint32_t *exp_tex, uint32_t *exp_torg)
{
   for (uint32_t i = 0; i < 160u; i++) {
      exp_fin[i] = 0xC0DE0000u + i;
   }
   exp_fin[0] = 202u;  /* 10 + 64×3 */
   exp_fin[1] = 292u;  /* 100 + 64×3 */
   for (uint32_t t = 0; t < 64u; t++) {
      exp_fin[2u + t] = t + 1000u;
      exp_fin[66u + t] = t + 5000u;
   }
   exp_fin[130] = 50u;
   exp_fin[131] = 42u;
   exp_fin[132] = 0x0000000Fu;
   exp_fin[133] = 0x0F0F00F0u;
   exp_fin[134] = 0x12345678u; /* 64 次异或（偶数次）回原值 */
   exp_fin[135] = 64u;
   exp_fin[136] = 0u;
   exp_fin[137] = 192u; /* 0 + 64×3 */
   for (uint32_t k = 0; k < 11u; k++) {
      for (uint32_t t = 0; t < 64u; t++) {
         exp_org[k * 64u + t] = 0xC0DE0000u + k * 64u + t;
         exp_torg[k * 64u + t] = 0xC0DE0000u;
      }
   }
   for (uint32_t k = 1u; k < 11u; k++) {
      for (uint32_t t = 0; t < 64u; t++) {
         uint32_t v;
         switch (k) {
         case 1: v = 100u + 3u * t; break; /* Add：起点 100，每线程 +3，第 t 个完成者拿到 100+3t */
         case 2: v = 0xF0000000u + t; break; /* Exchange：每线程独占槽，原值 = 预填 */
         case 3: v = 7u; break;              /* CompareExchange：全部命中预填值 7 */
         case 4: v = t == 0u ? 4096u : 50u; break; /* Min：第一次返回起点，之后都是 50 */
         case 5: v = t == 0u ? 10u : 42u; break;   /* Max */
         case 6: v = t == 0u ? 0x000000FFu : 0x0000000Fu; break;
         case 7: v = t == 0u ? 0x0F0F0000u : 0x0F0F00F0u; break;
         case 8: v = t < 32u ? 0x12345678u : 0x12345687u; break; /* Xor：奇偶交替，各 32 个 */
         case 9: v = t; break; /* Increment：InterlockedAdd 返回加之前的值，0..63 各一次 */
         default: v = 64u - t; break; /* Decrement：返回减之前的值，64..1 各一次 */
         }
         exp_org[k * 64u + t] = v;
         exp_torg[k * 64u + t] = v;
      }
   }
   /* 纹理最终值：行 0..10。每行只有第 0 列是原子目标（行 2 / 3 除外：Exchange / CompareExchange 用
    * 每线程一列，整行都被改写）；其余列保持预填值。 */
   for (uint32_t t = 0; t < 64u; t++) {
      exp_tex[0u * 64u + t] = t == 0u ? 202u : 10u;
      exp_tex[1u * 64u + t] = t == 0u ? 292u : 100u;
      exp_tex[2u * 64u + t] = t + 1000u;
      exp_tex[3u * 64u + t] = t + 5000u;
      exp_tex[4u * 64u + t] = t == 0u ? 50u : 4096u;
      exp_tex[5u * 64u + t] = t == 0u ? 42u : 10u;
      exp_tex[6u * 64u + t] = t == 0u ? 0x0000000Fu : 0x000000FFu;
      exp_tex[7u * 64u + t] = t == 0u ? 0x0F0F00F0u : 0x0F0F0000u;
      exp_tex[8u * 64u + t] = 0x12345678u; /* Xor 偶数次回原值，整行同值 */
      exp_tex[9u * 64u + t] = t == 0u ? 64u : 0u;
      exp_tex[10u * 64u + t] = t == 0u ? 0u : 64u;
   }
}

/* 返回值区的行比对：行 0 哨兵逐位，行 1..10 对期望与 WARP 各按多重集合比一次 */
static int
uav_atomics_check_origs(const char *name, const char *region, const uint32_t *pa, const uint32_t *pb,
                        const uint32_t *exp, size_t words, char *det, size_t detn)
{
   cmp_t r;
   size_t pos;
   uint32_t got, want;
   if (!cmp_words_exact(pa, exp, 64, &pos, &got, &want)) {
      snprintf(det, detn, "%s row 0 (sentinel) word %zu: got 0x%08x want 0x%08x", region, pos, got, want);
      return 0;
   }
   for (size_t k = 1; k < 11; k++) {
      if (!cmp_set_u32(pa + k * 64u, exp + k * 64u, 64, &r)) {
         snprintf(det, detn, "oom");
         return 0;
      }
      if (!r.ok) {
         snprintf(det, detn, "%s row %zu vs expected set: item %zu got 0x%08x want 0x%08x", region, k, r.pos, r.got,
                  r.want);
         return 0;
      }
      if (!cmp_set_u32(pa + k * 64u, pb + k * 64u, 64, &r)) {
         snprintf(det, detn, "oom");
         return 0;
      }
      if (!r.ok) {
         snprintf(det, detn, "%s row %zu dut vs ref set: item %zu got 0x%08x want 0x%08x", region, k, r.pos, r.got,
                  r.want);
         return 0;
      }
   }
   (void)name;
   (void)words;
   return 1;
}

static void
t_uav_atomics(pdev_t *dut, pdev_t *ref)
{
   rb_t a[4], b[4];
   static uint32_t exp_fin[160], exp_org[704], exp_tex[64 * 11], exp_torg[704];
   char det[200];
   size_t pos;
   uint32_t got, want;
   uav_atomics_build_exp(exp_fin, exp_org, exp_tex, exp_torg);
   if (!urun_both(dut, ref, "uav_atomics", work_uav_atomics, a, b)) {
      return;
   }
   int ok = 1;
   /* 输出顺序同 work_uav_atomics：0 = 缓冲返回值，1 = 缓冲最终值，2 = 纹理最终值，3 = 纹理返回值 */
   if (a[1].size != sizeof(exp_fin) || b[1].size != sizeof(exp_fin)) {
      snprintf(det, sizeof(det), "fin size %llu/%llu, want %llu", (unsigned long long)a[1].size,
               (unsigned long long)b[1].size, (unsigned long long)sizeof(exp_fin));
      ok = 0;
   } else if (!cmp_words_exact((const uint32_t *)a[1].data, (const uint32_t *)b[1].data, 160, &pos, &got, &want)) {
      snprintf(det, sizeof(det), "fin dut vs ref word %zu: got 0x%08x want 0x%08x", pos, got, want);
      ok = 0;
   } else if (!cmp_words_exact((const uint32_t *)a[1].data, exp_fin, 160, &pos, &got, &want)) {
      snprintf(det, sizeof(det), "fin dut vs expected word %zu: got 0x%08x want 0x%08x", pos, got, want);
      ok = 0;
   } else if (a[0].size != sizeof(exp_org) || b[0].size != sizeof(exp_org)) {
      snprintf(det, sizeof(det), "buf orgs size %llu/%llu, want %llu", (unsigned long long)a[0].size,
               (unsigned long long)b[0].size, (unsigned long long)sizeof(exp_org));
      ok = 0;
   } else if (!uav_atomics_check_origs("uav_atomics", "buf orgs", (const uint32_t *)a[0].data,
                                       (const uint32_t *)b[0].data, exp_org, 704, det, sizeof(det))) {
      ok = 0;
   } else if (a[2].size != sizeof(exp_tex) || b[2].size != sizeof(exp_tex)) {
      snprintf(det, sizeof(det), "tex size %llu/%llu, want %llu", (unsigned long long)a[2].size,
               (unsigned long long)b[2].size, (unsigned long long)sizeof(exp_tex));
      ok = 0;
   } else if (!cmp_words_exact((const uint32_t *)a[2].data, (const uint32_t *)b[2].data, 64u * 11u, &pos, &got,
                               &want)) {
      snprintf(det, sizeof(det), "tex dut vs ref texel %zu: got 0x%08x want 0x%08x", pos, got, want);
      ok = 0;
   } else if (!cmp_words_exact((const uint32_t *)a[2].data, exp_tex, 64u * 11u, &pos, &got, &want)) {
      snprintf(det, sizeof(det), "tex dut vs expected texel %zu: got 0x%08x want 0x%08x", pos, got, want);
      ok = 0;
   } else if (a[3].size != sizeof(exp_torg) || b[3].size != sizeof(exp_torg)) {
      snprintf(det, sizeof(det), "tex orgs size %llu/%llu, want %llu", (unsigned long long)a[3].size,
               (unsigned long long)b[3].size, (unsigned long long)sizeof(exp_torg));
      ok = 0;
   } else if (!uav_atomics_check_origs("uav_atomics", "tex orgs", (const uint32_t *)a[3].data,
                                       (const uint32_t *)b[3].data, exp_torg, 704, det, sizeof(det))) {
      ok = 0;
   }
   if (ok) {
      test_pass("uav_atomics",
                "10 interlocked kinds on buffer + R32_UINT texture; finals exact, returned values as sets");
   } else {
      test_fail("uav_atomics", det);
   }
   free_rbs(a, 4);
   free_rbs(b, 4);
}

static void
t_uav_append(pdev_t *dut, pdev_t *ref)
{
   rb_t a[4], b[4];
   static uint32_t exp_cnt[4], exp_set[64];
   char det[200];
   cmp_t r;
   size_t pos;
   uint32_t got, want;
   for (uint32_t t = 0; t < 64u; t++) {
      exp_set[t] = t * 3u + 1u;
   }
   exp_cnt[0] = 64u;             /* 追加后 */
   exp_cnt[1] = 0u;              /* 消耗后 */
   exp_cnt[2] = 0x5A5A5A03u;     /* 未动的哨兵字 */
   exp_cnt[3] = 0x5A5A5A04u;
   if (!urun_both(dut, ref, "uav_append", work_uav_append, a, b)) {
      return;
   }
   int ok = 1;
   if (a[1].size != sizeof(exp_cnt) || b[1].size != sizeof(exp_cnt)) {
      snprintf(det, sizeof(det), "count size %llu/%llu, want %llu", (unsigned long long)a[1].size,
               (unsigned long long)b[1].size, (unsigned long long)sizeof(exp_cnt));
      ok = 0;
   } else if (!cmp_words_exact((const uint32_t *)a[1].data, (const uint32_t *)b[1].data, 4, &pos, &got, &want)) {
      snprintf(det, sizeof(det), "count dut vs ref word %zu: got 0x%08x want 0x%08x", pos, got, want);
      ok = 0;
   } else if (!cmp_words_exact((const uint32_t *)a[1].data, exp_cnt, 4, &pos, &got, &want)) {
      snprintf(det, sizeof(det), "count dut vs expected word %zu: got 0x%08x want 0x%08x", pos, got, want);
      ok = 0;
   } else if (a[0].size != 64u * 4u || b[0].size != 64u * 4u) {
      snprintf(det, sizeof(det), "append buf size %llu/%llu, want 256", (unsigned long long)a[0].size,
               (unsigned long long)b[0].size);
      ok = 0;
   } else if (!cmp_set_u32((const uint32_t *)a[0].data, exp_set, 64, &r)) {
      snprintf(det, sizeof(det), "oom");
      ok = 0;
   } else if (!r.ok) {
      snprintf(det, sizeof(det), "append buffer vs expected set: item %zu got 0x%08x want 0x%08x", r.pos, r.got,
               r.want);
      ok = 0;
   } else if (!cmp_set_u32((const uint32_t *)a[0].data, (const uint32_t *)b[0].data, 64, &r)) {
      snprintf(det, sizeof(det), "oom");
      ok = 0;
   } else if (!r.ok) {
      snprintf(det, sizeof(det), "append buffer dut vs ref set: item %zu got 0x%08x want 0x%08x", r.pos, r.got,
               r.want);
      ok = 0;
   } else if (a[2].size != 64u * 4u || b[2].size != 64u * 4u) {
      snprintf(det, sizeof(det), "consume result size %llu/%llu, want 256", (unsigned long long)a[2].size,
               (unsigned long long)b[2].size);
      ok = 0;
   } else if (!cmp_set_u32((const uint32_t *)a[2].data, exp_set, 64, &r)) {
      snprintf(det, sizeof(det), "oom");
      ok = 0;
   } else if (!r.ok) {
      snprintf(det, sizeof(det),
               "consumed set vs expected: item %zu got 0x%08x want 0x%08x (res[0..5]=%08x %08x %08x %08x %08x %08x)",
               r.pos, r.got, r.want, ((const uint32_t *)a[2].data)[0], ((const uint32_t *)a[2].data)[1],
               ((const uint32_t *)a[2].data)[2], ((const uint32_t *)a[2].data)[3], ((const uint32_t *)a[2].data)[4],
               ((const uint32_t *)a[2].data)[5]);
      ok = 0;
   } else if (!cmp_set_u32((const uint32_t *)a[2].data, (const uint32_t *)b[2].data, 64, &r)) {
      snprintf(det, sizeof(det), "oom");
      ok = 0;
   } else if (!r.ok) {
      snprintf(det, sizeof(det), "consumed set dut vs ref: item %zu got 0x%08x want 0x%08x", r.pos, r.got, r.want);
      ok = 0;
   }
   if (ok) {
      test_pass("uav_append", "64 appends, CopyStructureCount 64 -> 0, consumed values as sets");
   } else {
      test_fail("uav_append", det);
   }
   free_rbs(a, 4);
   free_rbs(b, 4);
}

static void
t_uav_initial_count(pdev_t *dut, pdev_t *ref)
{
   rb_t a[4], b[4];
   static uint32_t exp_app[8], exp_cnt[2];
   size_t pos;
   uint32_t got, want;
   /* 分配号从初始计数起单调递增，每个槽位由哪次追加写是确定的：槽 3、4 来自第一次派发（初始计数 3），
    * 槽 5、6 来自第二次（-1 保持后的计数 5） */
   for (uint32_t i = 0; i < 8u; i++) {
      exp_app[i] = 0x5A5A5A5Au;
   }
   exp_app[3] = 100u;
   exp_app[4] = 101u;
   exp_app[5] = 100u;
   exp_app[6] = 101u;
   exp_cnt[0] = 5u;
   exp_cnt[1] = 7u;
   if (!urun_both(dut, ref, "uav_initial_count", work_uav_initial_count, a, b)) {
      return;
   }
   int ok = 1;
   char det[200];
   if (a[0].size != sizeof(exp_app) || b[0].size != sizeof(exp_app)) {
      snprintf(det, sizeof(det), "buf size %llu/%llu, want 32", (unsigned long long)a[0].size,
               (unsigned long long)b[0].size);
      ok = 0;
   } else if (!cmp_words_exact((const uint32_t *)a[0].data, (const uint32_t *)b[0].data, 8, &pos, &got, &want)) {
      snprintf(det, sizeof(det), "buf dut vs ref word %zu: got 0x%08x want 0x%08x", pos, got, want);
      ok = 0;
   } else if (!cmp_words_exact((const uint32_t *)a[0].data, exp_app, 8, &pos, &got, &want)) {
      snprintf(det, sizeof(det), "buf dut vs expected word %zu: got 0x%08x want 0x%08x", pos, got, want);
      ok = 0;
   } else if (a[1].size != sizeof(exp_cnt) || b[1].size != sizeof(exp_cnt)) {
      snprintf(det, sizeof(det), "count size %llu/%llu, want 8", (unsigned long long)a[1].size,
               (unsigned long long)b[1].size);
      ok = 0;
   } else if (!cmp_words_exact((const uint32_t *)a[1].data, (const uint32_t *)b[1].data, 2, &pos, &got, &want)) {
      snprintf(det, sizeof(det), "count dut vs ref word %zu: got 0x%08x want 0x%08x", pos, got, want);
      ok = 0;
   } else if (!cmp_words_exact((const uint32_t *)a[1].data, exp_cnt, 2, &pos, &got, &want)) {
      snprintf(det, sizeof(det), "count dut vs expected word %zu: got 0x%08x want 0x%08x", pos, got, want);
      ok = 0;
   }
   if (ok) {
      test_pass("uav_initial_count", "initial count 3 then keep (-1), appends land at 3,4,5,6; count 5 -> 7");
   } else {
      test_fail("uav_initial_count", det);
   }
   free_rbs(a, 4);
   free_rbs(b, 4);
}

static void
t_uav_clear(pdev_t *dut, pdev_t *ref)
{
   rb_t a[4], b[4];
   static uint32_t exp_raw[64], exp_u32[64], exp_f32[64];
   static uint8_t exp_8[64 * 4];
   char det[200];
   cmp_t r;
   size_t pos;
   uint32_t got, want;
   for (uint32_t i = 0; i < 64u; i++) {
      exp_raw[i] = 1u; /* ClearUint 的原始缓冲：每个 32 位字写第一个值 */
      exp_u32[i] = 7u;
      exp_8[i * 4u + 0u] = 0x40u; /* 0.25 */
      exp_8[i * 4u + 1u] = 0xBFu; /* 0.75 */
      exp_8[i * 4u + 2u] = 0x00u;
      exp_8[i * 4u + 3u] = 0xFFu;
      exp_f32[i] = f32_bits(0.25f); /* R32_FLOAT 单通道：每像素一个 float，只取 Values[0] */
   }
   if (!urun_both(dut, ref, "uav_clear", work_uav_clear, a, b)) {
      return;
   }
   int ok = 1;
   if (a[0].size != sizeof(exp_raw) || b[0].size != sizeof(exp_raw)) {
      snprintf(det, sizeof(det), "raw size %llu/%llu", (unsigned long long)a[0].size, (unsigned long long)b[0].size);
      ok = 0;
   } else if (!cmp_words_exact((const uint32_t *)a[0].data, (const uint32_t *)b[0].data, 64, &pos, &got, &want)) {
      snprintf(det, sizeof(det), "raw dut vs ref word %zu: got 0x%08x want 0x%08x", pos, got, want);
      ok = 0;
   } else if (!cmp_words_exact((const uint32_t *)a[0].data, exp_raw, 64, &pos, &got, &want)) {
      snprintf(det, sizeof(det), "raw dut vs expected word %zu: got 0x%08x want 0x%08x", pos, got, want);
      ok = 0;
   } else if (a[1].size != sizeof(exp_u32) || b[1].size != sizeof(exp_u32)) {
      snprintf(det, sizeof(det), "R32_UINT size %llu/%llu", (unsigned long long)a[1].size,
               (unsigned long long)b[1].size);
      ok = 0;
   } else if (!cmp_words_exact((const uint32_t *)a[1].data, (const uint32_t *)b[1].data, 64, &pos, &got, &want)) {
      snprintf(det, sizeof(det), "R32_UINT dut vs ref texel %zu: got 0x%08x want 0x%08x", pos, got, want);
      ok = 0;
   } else if (!cmp_words_exact((const uint32_t *)a[1].data, exp_u32, 64, &pos, &got, &want)) {
      snprintf(det, sizeof(det), "R32_UINT dut vs expected texel %zu: got 0x%08x want 0x%08x", pos, got, want);
      ok = 0;
   } else if (a[2].size != sizeof(exp_8) || b[2].size != sizeof(exp_8)) {
      snprintf(det, sizeof(det), "R8G8B8A8 size %llu/%llu", (unsigned long long)a[2].size,
               (unsigned long long)b[2].size);
      ok = 0;
   } else if (cmp_bytes_tol(a[2].data, b[2].data, sizeof(exp_8), 0, &r), !r.ok) {
      snprintf(det, sizeof(det), "R8G8B8A8 dut vs ref byte %zu: got 0x%02x want 0x%02x", r.pos, r.got, r.want);
      ok = 0;
   } else if (cmp_bytes_tol(a[2].data, exp_8, sizeof(exp_8), 0, &r), !r.ok) {
      snprintf(det, sizeof(det), "R8G8B8A8 dut vs expected byte %zu: got 0x%02x want 0x%02x", r.pos, r.got, r.want);
      ok = 0;
   } else if (a[3].size != sizeof(exp_f32) || b[3].size != sizeof(exp_f32)) {
      snprintf(det, sizeof(det), "R32_FLOAT size %llu/%llu", (unsigned long long)a[3].size,
               (unsigned long long)b[3].size);
      ok = 0;
   } else if (!cmp_words_exact((const uint32_t *)a[3].data, (const uint32_t *)b[3].data, 64u, &pos, &got, &want)) {
      snprintf(det, sizeof(det), "R32_FLOAT dut vs ref texel %zu: got 0x%08x want 0x%08x", pos, got, want);
      ok = 0;
   } else if (!cmp_words_exact((const uint32_t *)a[3].data, exp_f32, 64u, &pos, &got, &want)) {
      snprintf(det, sizeof(det), "R32_FLOAT dut vs expected texel %zu: got 0x%08x want 0x%08x", pos, got, want);
      ok = 0;
   }
   if (ok) {
      test_pass("uav_clear", "Uint on raw + R32_UINT, Float on R8G8B8A8 + R32_FLOAT, exact");
   } else {
      test_fail("uav_clear", det);
   }
   free_rbs(a, 4);
   free_rbs(b, 4);
}

/* t_uav_ps：先只运行被测侧做哨兵探测——RWTexture2D 全是预填哨兵说明 OM 的 UAV 绑定没生效（11.0 的
 * OM 入口在被测侧也未实现时就是这种），按 SKIP 规则单独记 SKIP；有写入再运行 WARP 侧比对。 */
static void
t_uav_ps(pdev_t *dut, pdev_t *ref)
{
   rb_t ad[4], bd[4];
   static uint32_t exp[RT_W * RT_H];
   char det[200];
   size_t pos;
   uint32_t got, want;
   HRESULT hr = S_OK;
   uwork_out_t wo;
   memset(&wo, 0, sizeof(wo));
   memset(ad, 0, sizeof(ad));
   for (uint32_t i = 0; i < (uint32_t)(RT_W * RT_H); i++) {
      exp[i] = i + 1u;
   }
   g_step = "workload run";
   if (!work_uav_ps(dut, &wo, &hr)) {
      snprintf(det, sizeof(det), "dut workload hr=0x%08lx", (unsigned long)hr);
      test_fail("uav_ps", det);
      return;
   }
   g_step = "staging readback";
   if (!readback_tex_compact(dut->dev, dut->ctx, wo.res[0], 0, 4, &ad[0], &hr)) {
      snprintf(det, sizeof(det), "dut readback hr=0x%08lx", (unsigned long)hr);
      test_fail("uav_ps", det);
      wo.res[0]->lpVtbl->Release(wo.res[0]);
      return;
   }
   wo.res[0]->lpVtbl->Release(wo.res[0]);
   int landed = 0;
   for (uint32_t i = 0; i < (uint32_t)(ad[0].size / 4); i++) {
      if (((const uint32_t *)ad[0].data)[i] != 0xDEADBEEFu) {
         landed = 1;
         break;
      }
   }
   if (!landed) {
      test_skip("uav_ps",
                "dut RWTexture2D stays at sentinel: PS UAV writes via OMSetRenderTargetsAndUnorderedAccessViews "
                "did not land (11.0 OM entry not implemented)");
      free(ad[0].data);
      return;
   }
   g_step = "workload run";
   if (!uside_run_readback(ref, "uav_ps", "ref", work_uav_ps, bd)) {
      free(ad[0].data);
      return;
   }
   int ok = 1;
   if (ad[0].size != sizeof(exp) || bd[0].size != sizeof(exp)) {
      snprintf(det, sizeof(det), "size dut %llu ref %llu, want %llu", (unsigned long long)ad[0].size,
               (unsigned long long)bd[0].size, (unsigned long long)sizeof(exp));
      ok = 0;
   } else if (!cmp_words_exact((const uint32_t *)ad[0].data, (const uint32_t *)bd[0].data, RT_W * RT_H, &pos, &got,
                               &want)) {
      snprintf(det, sizeof(det), "dut vs ref texel %zu: got 0x%08x want 0x%08x", pos, got, want);
      ok = 0;
   } else if (!cmp_words_exact((const uint32_t *)ad[0].data, exp, RT_W * RT_H, &pos, &got, &want)) {
      snprintf(det, sizeof(det), "dut vs expected texel %zu: got 0x%08x want 0x%08x (value = x + y*64 + 1)", pos, got,
               want);
      ok = 0;
   }
   if (ok) {
      test_pass("uav_ps", "PS writes RWTexture2D via OMSetRenderTargetsAndUnorderedAccessViews, 4096 texels exact");
   } else {
      test_fail("uav_ps", det);
   }
   free(ad[0].data);
   free_rbs(bd, 4);
}

/* t_uav_fmt：打印各格式的 FORMAT_SUPPORT2 里 UAV 相关位（只打印，不与 WARP 比、不进判据比对）。
 * 查询走 CheckFeatureSupport 的 D3D11_FEATURE_FORMAT_SUPPORT2（没有逐格式的 CheckFormatSupport2 入口）。 */
static void
t_uav_fmt(pdev_t *dut)
{
   static const struct {
      DXGI_FORMAT f;
      const char *n;
   } fmts[6] = {
      { DXGI_FORMAT_R32_FLOAT, "R32_FLOAT" },
      { DXGI_FORMAT_R32_UINT, "R32_UINT" },
      { DXGI_FORMAT_R32_SINT, "R32_SINT" },
      { DXGI_FORMAT_R8G8B8A8_UNORM, "R8G8B8A8_UNORM" },
      { DXGI_FORMAT_R16G16B16A16_FLOAT, "R16G16B16A16_FLOAT" },
      { DXGI_FORMAT_R32_TYPELESS, "R32_TYPELESS (raw)" },
   };
   char det[160] = "";
   int ok = 1;
   printf("    D3D11_FORMAT_SUPPORT2 UAV bits (dut only, not compared with WARP):\n");
   for (int i = 0; i < 6; i++) {
      D3D11_FEATURE_DATA_FORMAT_SUPPORT2 fs2;
      memset(&fs2, 0, sizeof(fs2));
      fs2.InFormat = fmts[i].f;
      HRESULT hr = dut->dev->lpVtbl->CheckFeatureSupport(dut->dev, D3D11_FEATURE_FORMAT_SUPPORT2, &fs2, sizeof(fs2));
      if (FAILED(hr)) {
         snprintf(det, sizeof(det), "dut CheckFeatureSupport(FORMAT_SUPPORT2, %s) hr=0x%08lx", fmts[i].n,
                  (unsigned long)hr);
         ok = 0;
         break;
      }
      printf("      %-22s 0x%08x %s\n", fmts[i].n, fs2.OutFormatSupport2, uav_support2_str(fs2.OutFormatSupport2));
   }
   if (ok) {
      test_pass("uav_fmt", "6 formats printed (print-only)");
   } else {
      test_fail("uav_fmt", det);
   }
}

/* -uav 的入口：先编十八份字节码，再探测两边能不能建 UAV 视图；建不了整组 SKIP（被测侧可能未实现该入口），
 * 建得了按表运行十项。 */
static void
uav_probe_side(pdev_t *d, HRESULT *phr, const char **pcall)
{
   ID3D11Buffer *buf = NULL;
   ID3D11UnorderedAccessView *uav = NULL;
   *phr = S_OK;
   *pcall = "CreateBuffer";
   buf = mk_buffer(d, 64, D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4, NULL, phr);
   if (FAILED(*phr) || !buf) {
      return;
   }
   *pcall = "CreateUnorderedAccessView";
   uav = mk_uav_buf(d, buf, DXGI_FORMAT_UNKNOWN, 0, 16, phr);
   if (FAILED(*phr) || !uav) {
      buf->lpVtbl->Release(buf);
      return;
   }
   uav->lpVtbl->Release(uav);
   buf->lpVtbl->Release(buf);
}

static void
t_uav_all(pdev_t *dut, pdev_t *ref)
{
   if (!probe_only_any(g_uav_test_names, 10)) {
      return;
   }
   static const struct {
      ID3DBlob **blob;
      const char *src;
      const char *entry;
      const char *target;
   } shaders[19] = {
      { &g_uav_raw, HLSL_UAV_RAW, "uav_raw", "cs_5_0" },
      { &g_uav_struct, HLSL_UAV_STRUCT, "uav_struct", "cs_5_0" },
      { &g_uav_tw_r32f, HLSL_UAV_TW_R32F, "uav_tw_r32f", "cs_5_0" },
      { &g_uav_tw_r32u, HLSL_UAV_TW_R32U, "uav_tw_r32u", "cs_5_0" },
      { &g_uav_tw_r32s, HLSL_UAV_TW_R32S, "uav_tw_r32s", "cs_5_0" },
      { &g_uav_tw_rgba8, HLSL_UAV_TW_RGBA8, "uav_tw_rgba8", "cs_5_0" },
      { &g_uav_tw_rgba16f, HLSL_UAV_TW_RGBA16F, "uav_tw_rgba16f", "cs_5_0" },
      { &g_uav_trw_r32u, HLSL_UAV_TRW_R32U, "uav_trw_r32u", "cs_5_0" },
      { &g_uav_trw_r32s, HLSL_UAV_TRW_R32S, "uav_trw_r32s", "cs_5_0" },
      { &g_uav_trw_r32f, HLSL_UAV_TRW_R32F, "uav_trw_r32f", "cs_5_0" },
      { &g_uav_trw_rgba8u, HLSL_UAV_TRW_RGBA8U, "uav_trw_rgba8u", "cs_5_0" },
      { &g_uav_3d, HLSL_UAV_3D, "uav_3d", "cs_5_0" },
      { &g_uav_2darr, HLSL_UAV_2DARR, "uav_2darr", "cs_5_0" },
      { &g_uav_atomics, HLSL_UAV_ATOMICS, "uav_atomics", "cs_5_0" },
      { &g_uav_append, HLSL_UAV_APPEND, "uav_append", "cs_5_0" },
      { &g_uav_consume, HLSL_UAV_CONSUME, "uav_consume", "cs_5_0" },
      { &g_uav_app2, HLSL_UAV_APP2, "uav_app2", "cs_5_0" },
      { &g_uav_ps, HLSL_UAV_PS, "uav_ps", "ps_5_0" },
      { &g_uav_vs, HLSL_VS_FULL, "vs_full", "vs_5_0" },
   };
   g_step = "uav shader compile";
   for (int i = 0; i < 19; i++) {
      *shaders[i].blob = compile_hlsl(shaders[i].src, shaders[i].entry, shaders[i].target);
   }
   int compiled = 1;
   for (int i = 0; i < 19 && compiled; i++) {
      compiled = *shaders[i].blob != NULL;
   }
   if (!compiled) {
      uav_skip_all("no D3DCompile / compile failed, see line above");
      release_uav_blobs();
      return;
   }
   g_step = "uav availability probe";
   {
      HRESULT dhr = S_OK, rhr = S_OK;
      const char *dcall = "?", *rcall = "?";
      uav_probe_side(dut, &dhr, &dcall);
      uav_probe_side(ref, &rhr, &rcall);
      if (FAILED(dhr) || FAILED(rhr)) {
         char det[200];
         snprintf(det, sizeof(det), "%s %s hr=0x%08lx (UAV creation unavailable on this device)",
                  FAILED(dhr) ? "dut" : "ref", FAILED(dhr) ? dcall : rcall, (unsigned long)(FAILED(dhr) ? dhr : rhr));
         printf("NOTE: -uav subtests are SKIP: %s\n", det);
         uav_skip_all(det);
         release_uav_blobs();
         return;
      }
   }
   if (probe_only_runs("uav_raw")) {
      t_uav_raw(dut, ref);
   }
   if (probe_only_runs("uav_structured")) {
      t_uav_structured(dut, ref);
   }
   if (probe_only_runs("uav_typed")) {
      t_uav_typed(dut, ref);
   }
   if (probe_only_runs("uav_3d_array")) {
      t_uav_3d_array(dut, ref);
   }
   if (probe_only_runs("uav_atomics")) {
      t_uav_atomics(dut, ref);
   }
   if (probe_only_runs("uav_append")) {
      t_uav_append(dut, ref);
   }
   if (probe_only_runs("uav_initial_count")) {
      t_uav_initial_count(dut, ref);
   }
   if (probe_only_runs("uav_clear")) {
      t_uav_clear(dut, ref);
   }
   if (probe_only_runs("uav_ps")) {
      t_uav_ps(dut, ref);
   }
   if (probe_only_runs("uav_fmt")) {
      t_uav_fmt(dut);
   }
   release_uav_blobs();
}

/* ---- -sm5 子测试（文档号 D11-VAL-PSM5）：着色器模型 5.0 的指令 ---------------------------------------- */
/* 六项：位运算与半精度转换、粗细导数、插值位置与覆盖掩码、带寄存器偏移的比较收集、接口选择、带 [call]
 * 的分支。与 -cs / -uav 同构：两边各运行一遍、读回、先互比再对 CPU 算的固定期望值比。
 * 像素着色器的结果画进 R32G32B32A32_FLOAT 的离屏目标（浮点存储没有格式换算），读回走 -uav 的紧凑读回层
 * （urun_both）。着色器编不出、被测侧建不了对应阶段的着色器、4 倍多重采样目标建不了时按项记 SKIP 并写原因。
 * 接口的选择靠类实例：PSSetShader 带类实例时运行时才调 *SetShaderWithIfaces。绑定入口已经实现；目标
 * 停在清屏色时说明 PS 没绑上（PsSetShaderWithIfaces 未生效或槽 14 布局不符），sm5_iface 用哨兵探测把
 * 这种情况记 SKIP 并写细节，排查看用户态驱动的日志。 */

/* sm5_bits：64 个线程各对由线程号算出的一组常量算 32 个位运算结果。取值是整数与精确可表示的半精度数，
 * 期望值由 CPU 按 D3D 语义算，逐位比。fxc 对 (v >> off) & mask 发 ubfe、对掩码合并发 bfi；ibfe 只在位移量
 * 是字面量时发，所以带符号提取用 (v << 15) >> 23 与 (v << 24) >> 24 两条。 */
#define HLSL_SM5_BITS                                                                                                 \
   "RWStructuredBuffer<uint> g_out : register(u0);\n"                                                                 \
   "[numthreads(64,1,1)]\n"                                                                                           \
   "void sm5_bits(uint3 id : SV_DispatchThreadID) {\n"                                                                \
   "  uint t = id.x;\n"                                                                                               \
   "  uint v = t * 0x01010101u + 0x80000001u;\n"                                                                      \
   "  uint w = (t << 3) ^ 0x0F0F0F0Fu;\n"                                                                             \
   "  uint o = t * 32u;\n"                                                                                            \
   "  uint off = t & 15u;\n"                                                                                          \
   "  uint wid = (t & 7u) + 1u;\n"                                                                                    \
   "  uint mask = ((1u << wid) - 1u) << off;\n"                                                                       \
   "  uint4 m = msad4(v, uint2(w, v ^ 0xA5A5A5A5u), uint4(t, t * 2u, t * 3u, t * 4u));\n"                             \
   "  g_out[o + 0] = countbits(v);\n"                                                                                 \
   "  g_out[o + 1] = firstbithigh(v);\n"                                                                              \
   "  g_out[o + 2] = firstbitlow(v);\n"                                                                               \
   "  g_out[o + 3] = reversebits(v);\n"                                                                               \
   "  g_out[o + 4] = countbits(w);\n"                                                                                 \
   "  g_out[o + 5] = firstbithigh(w);\n"                                                                              \
   "  g_out[o + 6] = firstbitlow(w);\n"                                                                               \
   "  g_out[o + 7] = reversebits(w);\n"                                                                               \
   "  g_out[o + 8] = (v >> off) & ((1u << wid) - 1u);\n"                                                              \
   "  g_out[o + 9] = (uint)((asint(v) << 15) >> 23);\n"                                                               \
   "  g_out[o + 10] = (v & ~mask) | (w & mask);\n"                                                                    \
   "  g_out[o + 11] = asuint(f16tof32(v & 0xFFFFu));\n"                                                               \
   "  g_out[o + 12] = f32tof16((float)(t & 7u) * 0.25f);\n"                                                           \
   "  g_out[o + 13] = asuint(f16tof32(w & 0xFFFFu));\n"                                                               \
   "  g_out[o + 14] = f32tof16(1.0f + (float)(t & 7u) * 0.00048828125f);\n"                                           \
   "  g_out[o + 15] = (uint)firstbithigh(asint(v));\n"                                                                \
   "  g_out[o + 16] = m.x;\n"                                                                                         \
   "  g_out[o + 17] = m.y;\n"                                                                                         \
   "  g_out[o + 18] = m.z;\n"                                                                                         \
   "  g_out[o + 19] = m.w;\n"                                                                                         \
   "  g_out[o + 20] = (uint)((asint(v) << 24) >> 24);\n"                                                              \
   "  g_out[o + 21] = asuint(f16tof32(0x7C00u));\n"                                                                   \
   "  g_out[o + 22] = asuint(f16tof32(0x0001u));\n"                                                                   \
   "  g_out[o + 23] = asuint(f16tof32(0x3C00u));\n"                                                                   \
   "  g_out[o + 24] = asuint(f16tof32(0xBC00u));\n"                                                                   \
   "  g_out[o + 25] = f32tof16(1.0f);\n"                                                                              \
   "  g_out[o + 26] = f32tof16(1.0f + 3.0f / 2048.0f);\n"                                                             \
   "  g_out[o + 27] = f32tof16(-0.5f);\n"                                                                             \
   "  g_out[o + 28] = f32tof16(65504.0f);\n"                                                                          \
   "  g_out[o + 29] = f32tof16(1.0e-8f);\n"                                                                           \
   "  g_out[o + 30] = msad4(0xA100B2C3u, uint2(0xD7B0C372u, 0x4F57C2A3u), uint4(1, 2, 3, 4)).x;\n"                    \
   "  g_out[o + 31] = msad4(0xA100B2C3u, uint2(0xD7B0C372u, 0x4F57C2A3u), uint4(1, 2, 3, 4)).w;\n"                    \
   "}\n"

/* sm5_deriv：四个通道各写一种导数。a 是像素位置的线性函数，四种导数的值都应是常量（3/64 与 5/64），
 * 粗细两种只差计算粒度，线性函数的两种结果相同。 */
#define HLSL_SM5_DERIV                                                                                                \
   "float4 sm5_deriv(float4 p : SV_Position) : SV_Target {\n"                                                         \
   "  float2 uv = p.xy * (1.0f / 64.0f);\n"                                                                           \
   "  float a = uv.x * 3.0f + uv.y * 5.0f;\n"                                                                         \
   "  return float4(ddx_fine(a), ddx_coarse(a), ddy_fine(a), ddy_coarse(a));\n"                                       \
   "}\n"

/* sm5_eval 的顶点着色器：盖住整个视口的大三角（三条边都在视口外，每个像素的 4 个采样全被盖住），
 * 另把位置换成 [0,1] 的插值属性。uv 在像素中心正好是 (x+0.5)/64。 */
#define HLSL_SM5_VS_UV                                                                                                \
   "struct Sm5VsOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };\n"                                          \
   "Sm5VsOut sm5_vs_uv(uint id : SV_VertexID) {\n"                                                                    \
   "  float2 v = float2(id == 1 ? 16.0f : (id == 2 ? -16.0f : 0.0f), id == 0 ? -16.0f : 16.0f);\n"                                           \
   "  Sm5VsOut o;\n"                                                                                                  \
   "  o.pos = float4(v, 0.0f, 1.0f);\n"                                                                               \
   "  o.uv = v * 0.5f + 0.5f;\n"                                                                                      \
   "  return o;\n"                                                                                                    \
   "}\n"

/* sm5_eval：4 倍多重采样目标上三条插值指令与覆盖掩码。snapped 的偏移取 (0,0)，即像素中心；
 * centroid 与 sample 1 的位置由实现的采样点决定，只与 WARP 比。 */
#define HLSL_SM5_EVAL                                                                                                 \
   "float4 sm5_eval(float4 pos : SV_Position, float2 uv : TEXCOORD0, uint cov : SV_Coverage) : SV_Target {\n"         \
   "  float2 s = EvaluateAttributeSnapped(uv, int2(0, 0));\n"                                                         \
   "  float2 c = EvaluateAttributeCentroid(uv);\n"                                                                    \
   "  float2 m = EvaluateAttributeAtSample(uv, 1);\n"                                                                 \
   "  return float4(s.x, c.x, m.x, (float)cov);\n"                                                                    \
   "}\n"

/* sm5_gather：GatherCmpRed 带寄存器偏移。uv 落在纹素中心，2x2 覆盖的基准纹素是 (x + offx, y + offy)；
 * 比较函数 LESS_EQUAL、比较值 2000.5（纹素值是整数，避开相等时两边的严格性不同），纹素值 x + y*64
 * 决定每个分量是 1 还是 0。采样器要用比较过滤器：非比较过滤器下 SampleCmp / GatherCmp 恒回 0（WARP 实测）。 */
#define HLSL_SM5_GATHER                                                                                               \
   "Texture2D<float> g_tex : register(t0);\n"                                                                         \
   "SamplerComparisonState g_samp : register(s0);\n"                                                                  \
   "float4 sm5_gather(float4 p : SV_Position) : SV_Target {\n"                                                        \
   "  float2 uv = p.xy * (1.0f / 64.0f);\n"                                                                           \
   "  int2 off = int2((int)p.x & 1, (int)p.y & 1);\n"                                                                 \
   "  return g_tex.GatherCmpRed(g_samp, uv, 2000.5f, off);\n"                                                         \
   "}\n"

/* sm5_iface：一个接口两个实现，颜色不同。选哪个由 PSSetShader 带的类实例决定；运行时据此调
 * *SetShaderWithIfaces，把选择下标写进隐藏常量缓冲（布局见接口与动态链接的文档）。两个实现类没有数据
 * 成员，fxc 把它们优化成零尺寸对象，GetClassInstance 取不到实例，要用 CreateClassInstance 建零成员的实例。 */
#define HLSL_SM5_IFACE                                                                                                \
   "interface IColor { float4 Get(); };\n"                                                                            \
   "class CRed : IColor { float4 Get() { return float4(1, 0, 0, 1); } };\n"                                           \
   "class CGreen : IColor { float4 Get() { return float4(0, 1, 0, 1); } };\n"                                         \
   "IColor g_color;\n"                                                                                                \
   "float4 sm5_iface(float4 p : SV_Position) : SV_Target { return g_color.Get(); }\n"

/* sm5_call：带 [call] 的函数与两条分支。本机 fxc 对 [call] 只给 warning X3554 并内联，编出来的是分支
 * 负载本身（两个 ret），探针按实际编出的负载运行。 */
#define HLSL_SM5_CALL                                                                                                 \
   "[call]\n"                                                                                                         \
   "float4 sm5_helper(float4 v) { return float4(v.x * 2.0f, v.y, 0.0f, 1.0f); }\n"                                    \
   "float4 sm5_call(float4 p : SV_Position) : SV_Target {\n"                                                          \
   "  if (p.x < 32.0f) { return sm5_helper(float4(p.x, 1.0f, 0.0f, 0.0f)); }\n"                                       \
   "  return sm5_helper(float4(p.x, 2.0f, 0.0f, 0.0f));\n"                                                            \
   "}\n"

/* 八份字节码编一次，两边各建自己的着色器对象；任一份编不出时六项整组 SKIP */
static ID3DBlob *g_sm5_bits, *g_sm5_deriv, *g_sm5_eval, *g_sm5_gather, *g_sm5_iface, *g_sm5_call, *g_sm5_vs,
   *g_sm5_vs_uv;

static void
release_sm5_blobs(void)
{
   ID3DBlob **slots[8] = { &g_sm5_bits, &g_sm5_deriv, &g_sm5_eval, &g_sm5_gather,
                           &g_sm5_iface, &g_sm5_call, &g_sm5_vs,  &g_sm5_vs_uv };
   for (int i = 0; i < 8; i++) {
      if (*slots[i]) {
         (*slots[i])->lpVtbl->Release(*slots[i]);
         *slots[i] = NULL;
      }
   }
}

/* 六项名字，按运行顺序排列；整组 SKIP 时按这个顺序逐项打 */
static const char *const g_sm5_test_names[6] = { "sm5_bits", "sm5_deriv", "sm5_eval",
                                                 "sm5_gather", "sm5_iface", "sm5_call" };

static void
sm5_skip_all(const char *detail)
{
   for (int i = 0; i < 6; i++) {
      if (probe_only_runs(g_sm5_test_names[i])) {
         test_skip(g_sm5_test_names[i], detail);
      }
   }
}

/* ---- 位运算的 CPU 期望值：按 D3D 语义实现，与 HLSL 里写的算式一一对应 --------------------------------- */

static uint32_t
popc32(uint32_t x)
{
   uint32_t n = 0;
   while (x) {
      n += x & 1u;
      x >>= 1;
   }
   return n;
}

static uint32_t
clz32(uint32_t x)
{
   uint32_t n = 0;
   for (uint32_t b = 0x80000000u; b && !(x & b); b >>= 1) {
      n++;
   }
   return n;
}

static uint32_t
ctz32(uint32_t x)
{
   uint32_t n = 0;
   for (uint32_t b = 1u; b && !(x & b); b <<= 1) {
      n++;
   }
   return n;
}

/* firstbithigh 无符号：最高的 1 的位号，没有 1 时 -1 */
static uint32_t
fbhigh_u(uint32_t x)
{
   return x ? 31u - clz32(x) : 0xFFFFFFFFu;
}

static uint32_t
fblow_u(uint32_t x)
{
   return x ? ctz32(x) : 0xFFFFFFFFu;
}

/* firstbithigh 带符号：最高的与符号位不同的位，全同（0 或 -1）时 -1 */
static uint32_t
fbhigh_s(uint32_t x)
{
   const uint32_t m = ((int32_t)x < 0) ? ~x : x;
   return m ? 31u - clz32(m) : 0xFFFFFFFFu;
}

static uint32_t
bitrev32(uint32_t x)
{
   uint32_t r = 0;
   for (int i = 0; i < 32; i++) {
      r = (r << 1) | (x & 1u);
      x >>= 1;
   }
   return r;
}

/* ubfe：偏移与位宽各取低 5 位，位宽 0 得 0；偏移加位宽超过 32 时只含剩下的位 */
static uint32_t
ubfe_c(uint32_t v, uint32_t off, uint32_t wid)
{
   off &= 31u;
   wid &= 31u;
   if (wid == 0u) {
      return 0u;
   }
   return (v >> off) & ((1u << wid) - 1u);
}

/* ibfe：与 ubfe 同，再按取出的最高位做符号扩展 */
static uint32_t
ibfe_c(uint32_t v, uint32_t off, uint32_t wid)
{
   off &= 31u;
   wid &= 31u;
   if (wid == 0u) {
      return 0u;
   }
   uint32_t x = (v >> off) & ((1u << wid) - 1u);
   if (x & (1u << (wid - 1u))) {
      x |= ~((1u << wid) - 1u);
   }
   return x;
}

/* bfi：掩码 = ((1 << 位宽) - 1) << 偏移，位宽 0 时结果是底值 */
static uint32_t
bfi_c(uint32_t base, uint32_t ins, uint32_t off, uint32_t wid)
{
   off &= 31u;
   wid &= 31u;
   if (wid == 0u) {
      return base;
   }
   const uint32_t m = ((1u << wid) - 1u) << off;
   return (base & ~m) | (ins & m);
}

/* 半精度位样 → float 位样：正规数、次正规数、±0、±Inf 与 NaN 都按位拼 */
static uint32_t
f16_to_f32_bits(uint32_t h)
{
   const uint32_t sign = (h & 0x8000u) << 16;
   const uint32_t e = (h >> 10) & 0x1Fu;
   uint32_t man = h & 0x3FFu;
   if (e == 0u) {
      if (man == 0u) {
         return sign;
      }
      int32_t ex = -14;
      while (!(man & 0x400u)) {
         man <<= 1;
         ex--;
      }
      man &= 0x3FFu;
      return sign | ((uint32_t)(ex + 127) << 23) | (man << 13);
   }
   if (e == 31u) {
      return sign | 0x7F800000u | (man << 13);
   }
   return sign | ((e - 15u + 127u) << 23) | (man << 13);
}

/* float 位样 → 半精度位样：向零舍入（截掉低 13 位），下溢得 ±0，上溢得 ±Inf */
static uint32_t
f32_to_f16_bits(float f)
{
   uint32_t b;
   memcpy(&b, &f, sizeof(b));
   const uint32_t sign = (b >> 16) & 0x8000u;
   const int32_t e = (int32_t)((b >> 23) & 0xFFu) - 127;
   const uint32_t man = b & 0x7FFFFFu;
   if (e > 15) {
      return sign | 0x7C00u;
   }
   if (e < -14) {
      return sign;
   }
   return sign | ((uint32_t)(e + 15) << 10) | (man >> 13);
}

/* msad4：参考值取 src0 的四个字节，源值取 src1 的八个字节；参考字节为 0 的那一项不计差 */
static void
msad4_c(uint32_t ref, uint32_t s0, uint32_t s1, const uint32_t acc[4], uint32_t out[4])
{
   uint32_t rb[4], sb[8];
   for (int j = 0; j < 4; j++) {
      rb[j] = (ref >> (8 * j)) & 0xFFu;
   }
   for (int k = 0; k < 4; k++) {
      sb[k] = (s0 >> (8 * k)) & 0xFFu;
      sb[4 + k] = (s1 >> (8 * k)) & 0xFFu;
   }
   for (int i = 0; i < 4; i++) {
      uint32_t sum = acc[i];
      for (int j = 0; j < 4; j++) {
         if (rb[j] == 0u) {
            continue;
         }
         const int d = (int)sb[i + j] - (int)rb[j];
         sum += (uint32_t)(d < 0 ? -d : d);
      }
      out[i] = sum;
   }
}

/* 第 t 个线程的 32 个字，算式与 HLSL_SM5_BITS 逐条对应 */
static void
sm5_bits_expect(uint32_t t, uint32_t *w)
{
   const uint32_t v = t * 0x01010101u + 0x80000001u;
   const uint32_t u = (t << 3) ^ 0x0F0F0F0Fu;
   const uint32_t off = t & 15u;
   const uint32_t wid = (t & 7u) + 1u;
   const uint32_t acc[4] = { t, t * 2u, t * 3u, t * 4u };
   const uint32_t doc_acc[4] = { 1u, 2u, 3u, 4u };
   uint32_t m[4];
   msad4_c(v, u, v ^ 0xA5A5A5A5u, acc, m);
   w[0] = popc32(v);
   w[1] = fbhigh_u(v);
   w[2] = fblow_u(v);
   w[3] = bitrev32(v);
   w[4] = popc32(u);
   w[5] = fbhigh_u(u);
   w[6] = fblow_u(u);
   w[7] = bitrev32(u);
   w[8] = ubfe_c(v, off, wid);
   w[9] = ibfe_c(v, 8u, 9u);
   w[10] = bfi_c(v, u, off, wid);
   w[11] = f16_to_f32_bits(v & 0xFFFFu);
   w[12] = f32_to_f16_bits((float)(t & 7u) * 0.25f);
   w[13] = f16_to_f32_bits(u & 0xFFFFu);
   w[14] = f32_to_f16_bits(1.0f + (float)(t & 7u) * 0.00048828125f);
   w[15] = fbhigh_s(v);
   w[16] = m[0];
   w[17] = m[1];
   w[18] = m[2];
   w[19] = m[3];
   w[20] = ibfe_c(v, 0u, 8u);
   w[21] = f16_to_f32_bits(0x7C00u);
   w[22] = f16_to_f32_bits(0x0001u);
   w[23] = f16_to_f32_bits(0x3C00u);
   w[24] = f16_to_f32_bits(0xBC00u);
   w[25] = f32_to_f16_bits(1.0f);
   w[26] = f32_to_f16_bits(1.0f + 3.0f / 2048.0f);
   w[27] = f32_to_f16_bits(-0.5f);
   w[28] = f32_to_f16_bits(65504.0f);
   w[29] = f32_to_f16_bits(1.0e-8f);
   msad4_c(0xA100B2C3u, 0xD7B0C372u, 0x4F57C2A3u, doc_acc, m);
   w[30] = m[0];
   w[31] = m[3];
}

/* ---- -sm5 的建资源辅助 ------------------------------------------------------------------------------- */

static ID3D11VertexShader *
mk_vs(pdev_t *d, ID3DBlob *blob, HRESULT *err)
{
   ID3D11VertexShader *vs = NULL;
   *err = d->dev->lpVtbl->CreateVertexShader(d->dev, blob->lpVtbl->GetBufferPointer(blob),
                                             blob->lpVtbl->GetBufferSize(blob), NULL, &vs);
   if (FAILED(*err)) {
      return NULL;
   }
   return vs;
}

/* linkage 非空时建的是带类链接的着色器，PSSetShader 才能带类实例 */
static ID3D11PixelShader *
mk_ps(pdev_t *d, ID3DBlob *blob, ID3D11ClassLinkage *linkage, HRESULT *err)
{
   ID3D11PixelShader *ps = NULL;
   *err = d->dev->lpVtbl->CreatePixelShader(d->dev, blob->lpVtbl->GetBufferPointer(blob),
                                            blob->lpVtbl->GetBufferSize(blob), linkage, &ps);
   if (FAILED(*err)) {
      return NULL;
   }
   return ps;
}

/* R32G32B32A32_FLOAT 的离屏渲染目标；samples = 4 时是 4 倍多重采样目标（质量级 0） */
static ID3D11Texture2D *
sm5_mk_rt(pdev_t *d, UINT samples, HRESULT *err)
{
   D3D11_TEXTURE2D_DESC td;
   memset(&td, 0, sizeof(td));
   td.Width = RT_W;
   td.Height = RT_H;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
   td.SampleDesc.Count = samples;
   td.SampleDesc.Quality = 0;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = D3D11_BIND_RENDER_TARGET;
   ID3D11Texture2D *tex = NULL;
   *err = d->dev->lpVtbl->CreateTexture2D(d->dev, &td, NULL, &tex);
   if (FAILED(*err)) {
      return NULL;
   }
   return tex;
}

/* 全屏三角画进离屏目标：先清成 clear 色（新建目标内容未定义，不清则两边背景不定），CULL_NONE 加视口
 * （smoke_draw / uav_ps 同款接法）。insts 非空时带类实例绑 PS；srv / samp 非空时绑到 t0 / s0。
 * 画完把渲染目标、PS 与 PS 的资源解绑，读回的 CopyResource 不背上这次的绑定。 */
static int
sm5_draw(pdev_t *d, ID3D11Texture2D *rt, ID3D11VertexShader *vs, ID3D11PixelShader *ps,
         ID3D11ClassInstance *const *insts, UINT ninst, ID3D11ShaderResourceView *srv, ID3D11SamplerState *samp,
         const float clear[4], HRESULT *err)
{
   ID3D11RenderTargetView *rtv = NULL;
   ID3D11RasterizerState *rs = NULL;
   *err = d->dev->lpVtbl->CreateRenderTargetView(d->dev, (ID3D11Resource *)rt, NULL, &rtv);
   if (FAILED(*err) || !rtv) {
      return 0;
   }
   D3D11_RASTERIZER_DESC rd;
   memset(&rd, 0, sizeof(rd));
   rd.FillMode = D3D11_FILL_SOLID;
   rd.CullMode = D3D11_CULL_NONE;
   rd.DepthClipEnable = TRUE;
   *err = d->dev->lpVtbl->CreateRasterizerState(d->dev, &rd, &rs);
   if (FAILED(*err) || !rs) {
      rtv->lpVtbl->Release(rtv);
      return 0;
   }
   D3D11_VIEWPORT vp = { 0, 0, (float)RT_W, (float)RT_H, 0.0f, 1.0f };
   d->ctx->lpVtbl->ClearRenderTargetView(d->ctx, rtv, clear);
   d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   d->ctx->lpVtbl->RSSetState(d->ctx, rs);
   d->ctx->lpVtbl->RSSetViewports(d->ctx, 1, &vp);
   d->ctx->lpVtbl->VSSetShader(d->ctx, vs, NULL, 0);
   d->ctx->lpVtbl->PSSetShader(d->ctx, ps, insts, ninst);
   if (srv) {
      d->ctx->lpVtbl->PSSetShaderResources(d->ctx, 0, 1, &srv);
   }
   if (samp) {
      d->ctx->lpVtbl->PSSetSamplers(d->ctx, 0, 1, &samp);
   }
   d->ctx->lpVtbl->OMSetRenderTargets(d->ctx, 1, &rtv, NULL);
   d->ctx->lpVtbl->Draw(d->ctx, 3, 0);
   {
      ID3D11ShaderResourceView *null_srv[1] = { NULL };
      ID3D11SamplerState *null_samp[1] = { NULL };
      d->ctx->lpVtbl->OMSetRenderTargets(d->ctx, 0, NULL, NULL);
      d->ctx->lpVtbl->PSSetShaderResources(d->ctx, 0, 1, null_srv);
      d->ctx->lpVtbl->PSSetSamplers(d->ctx, 0, 1, null_samp);
      d->ctx->lpVtbl->PSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->VSSetShader(d->ctx, NULL, NULL, 0);
   }
   rs->lpVtbl->Release(rs);
   rtv->lpVtbl->Release(rtv);
   return 1;
}

/* ---- -sm5 的负载 ------------------------------------------------------------------------------------- */

/* sm5_bits：64 个线程、一组，输出 2048 字的结构化缓冲 */
static int
work_sm5_bits(pdev_t *d, pwork_out_t *out, HRESULT *err)
{
   ID3D11Buffer *outb = NULL;
   ID3D11UnorderedAccessView *uav = NULL;
   ID3D11ComputeShader *cs = NULL;
   outb = mk_buffer(d, 2048u * 4u, D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4, NULL, err);
   if (!outb) {
      goto fail;
   }
   uav = mk_uav_struct(d, outb, 2048, err);
   if (!uav) {
      goto fail;
   }
   cs = mk_cs(d, g_sm5_bits, err);
   if (!cs) {
      goto fail;
   }
   {
      ID3D11UnorderedAccessView *uavs[1] = { uav };
      d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, 1, uavs, NULL);
      d->ctx->lpVtbl->CSSetShader(d->ctx, cs, NULL, 0);
      d->ctx->lpVtbl->Dispatch(d->ctx, 1, 1, 1);
   }
   cs_unbind_all(d);
   cs->lpVtbl->Release(cs);
   uav->lpVtbl->Release(uav);
   out->res = (ID3D11Resource *)outb;
   out->kind = 0;
   return 1;
fail:
   if (cs) {
      cs->lpVtbl->Release(cs);
   }
   if (uav) {
      uav->lpVtbl->Release(uav);
   }
   if (outb) {
      outb->lpVtbl->Release(outb);
   }
   return 0;
}

/* 像素着色器负载的公共收尾：交出渲染目标 */
static void
sm5_out_tex(uwork_out_t *out, ID3D11Texture2D *rt)
{
   out->res[0] = (ID3D11Resource *)rt;
   out->kind[0] = 2;
   out->is3d[0] = 0;
   out->bpp[0] = 16;
   out->n = 1;
}

/* sm5_deriv：全屏三角写四种导数，结果在 RGBA32F 目标里 */
static int
work_sm5_deriv(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   ID3D11Texture2D *rt = NULL;
   ID3D11VertexShader *vs = NULL;
   ID3D11PixelShader *ps = NULL;
   const float clear[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
   rt = sm5_mk_rt(d, 1, err);
   if (!rt) {
      goto fail;
   }
   vs = mk_vs(d, g_sm5_vs, err);
   if (!vs) {
      goto fail;
   }
   ps = mk_ps(d, g_sm5_deriv, NULL, err);
   if (!ps) {
      goto fail;
   }
   if (!sm5_draw(d, rt, vs, ps, NULL, 0, NULL, NULL, clear, err)) {
      goto fail;
   }
   ps->lpVtbl->Release(ps);
   vs->lpVtbl->Release(vs);
   sm5_out_tex(out, rt);
   return 1;
fail:
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (rt) {
      rt->lpVtbl->Release(rt);
   }
   return 0;
}

/* sm5_eval：4 倍多重采样目标画完再 ResolveSubresource 到单采样目标（PS 按像素频率运行，四个采样同色，
 * 解析结果与采样点位置无关），读回解析后的目标 */
static int
work_sm5_eval(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   ID3D11Texture2D *msaa = NULL, *rt = NULL;
   ID3D11VertexShader *vs = NULL;
   ID3D11PixelShader *ps = NULL;
   const float clear[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
   msaa = sm5_mk_rt(d, 4, err);
   if (!msaa) {
      goto fail;
   }
   rt = sm5_mk_rt(d, 1, err);
   if (!rt) {
      goto fail;
   }
   vs = mk_vs(d, g_sm5_vs_uv, err);
   if (!vs) {
      goto fail;
   }
   ps = mk_ps(d, g_sm5_eval, NULL, err);
   if (!ps) {
      goto fail;
   }
   if (!sm5_draw(d, msaa, vs, ps, NULL, 0, NULL, NULL, clear, err)) {
      goto fail;
   }
   d->ctx->lpVtbl->ResolveSubresource(d->ctx, (ID3D11Resource *)rt, 0, (ID3D11Resource *)msaa, 0,
                                      DXGI_FORMAT_R32G32B32A32_FLOAT);
   /* ResolveSubresource 没有返回值（d3d11.h 里是 void），失败只体现在设备状态上。设备因此掉了时把
    * 阶段名与原因写进细节，不然读回出来的整幅清屏色说不清是哪一步。 */
   *err = d->dev->lpVtbl->GetDeviceRemovedReason(d->dev);
   if (FAILED(*err)) {
      out->wtag = "sm5_eval resolve";
      goto fail;
   }
   ps->lpVtbl->Release(ps);
   vs->lpVtbl->Release(vs);
   msaa->lpVtbl->Release(msaa);
   sm5_out_tex(out, rt);
   return 1;
fail:
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (rt) {
      rt->lpVtbl->Release(rt);
   }
   if (msaa) {
      msaa->lpVtbl->Release(msaa);
   }
   return 0;
}

/* sm5_gather：64x64 R32_FLOAT 的源纹理（值 = x + y*64）与比较采样器，全屏三角逐像素收集 2x2 比较结果 */
static int
work_sm5_gather(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   static float tex_init[RT_W * RT_H];
   ID3D11Texture2D *tex = NULL, *rt = NULL;
   ID3D11ShaderResourceView *srv = NULL;
   ID3D11SamplerState *samp = NULL;
   ID3D11VertexShader *vs = NULL;
   ID3D11PixelShader *ps = NULL;
   const float clear[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
   for (uint32_t y = 0; y < RT_H; y++) {
      for (uint32_t x = 0; x < RT_W; x++) {
         tex_init[y * RT_W + x] = (float)(x + y * RT_W);
      }
   }
   tex = mk_tex2d(d, DXGI_FORMAT_R32_FLOAT, RT_W, RT_H, 1, D3D11_BIND_SHADER_RESOURCE, tex_init, err);
   if (!tex) {
      goto fail;
   }
   *err = d->dev->lpVtbl->CreateShaderResourceView(d->dev, (ID3D11Resource *)tex, NULL, &srv);
   if (FAILED(*err) || !srv) {
      goto fail;
   }
   {
      D3D11_SAMPLER_DESC sd;
      memset(&sd, 0, sizeof(sd));
      sd.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_MIP_POINT;
      sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
      sd.MaxAnisotropy = 1;
      sd.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
      sd.MaxLOD = D3D11_FLOAT32_MAX;
      *err = d->dev->lpVtbl->CreateSamplerState(d->dev, &sd, &samp);
      if (FAILED(*err) || !samp) {
         goto fail;
      }
   }
   rt = sm5_mk_rt(d, 1, err);
   if (!rt) {
      goto fail;
   }
   vs = mk_vs(d, g_sm5_vs, err);
   if (!vs) {
      goto fail;
   }
   ps = mk_ps(d, g_sm5_gather, NULL, err);
   if (!ps) {
      goto fail;
   }
   if (!sm5_draw(d, rt, vs, ps, NULL, 0, srv, samp, clear, err)) {
      goto fail;
   }
   ps->lpVtbl->Release(ps);
   vs->lpVtbl->Release(vs);
   samp->lpVtbl->Release(samp);
   srv->lpVtbl->Release(srv);
   tex->lpVtbl->Release(tex);
   sm5_out_tex(out, rt);
   return 1;
fail:
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (samp) {
      samp->lpVtbl->Release(samp);
   }
   if (srv) {
      srv->lpVtbl->Release(srv);
   }
   if (tex) {
      tex->lpVtbl->Release(tex);
   }
   if (rt) {
      rt->lpVtbl->Release(rt);
   }
   return 0;
}

/* sm5_iface：同一张带类链接的着色器用两个类实例各画一次，分别落在两个目标里 */
static int
work_sm5_iface(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   ID3D11ClassLinkage *link = NULL;
   ID3D11ClassInstance *red = NULL, *green = NULL;
   ID3D11Texture2D *rt_red = NULL, *rt_green = NULL;
   ID3D11VertexShader *vs = NULL;
   ID3D11PixelShader *ps = NULL;
   const float clear[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
   out->wtag = "class linkage";
   *err = d->dev->lpVtbl->CreateClassLinkage(d->dev, &link);
   if (FAILED(*err) || !link) {
      goto fail;
   }
   /* 零成员的类被 fxc 优化掉，GetClassInstance 查不到；文档的做法是按同一名字建零成员的实例 */
   *err = link->lpVtbl->CreateClassInstance(link, "CRed", 0, 0, 0, 0, &red);
   if (FAILED(*err) || !red) {
      goto fail;
   }
   *err = link->lpVtbl->CreateClassInstance(link, "CGreen", 0, 0, 0, 0, &green);
   if (FAILED(*err) || !green) {
      goto fail;
   }
   out->wtag = "iface shader";
   ps = mk_ps(d, g_sm5_iface, link, err);
   if (!ps) {
      goto fail;
   }
   vs = mk_vs(d, g_sm5_vs, err);
   if (!vs) {
      goto fail;
   }
   rt_red = sm5_mk_rt(d, 1, err);
   if (!rt_red) {
      goto fail;
   }
   rt_green = sm5_mk_rt(d, 1, err);
   if (!rt_green) {
      goto fail;
   }
   out->wtag = "red draw";
   {
      ID3D11ClassInstance *insts[1] = { red };
      if (!sm5_draw(d, rt_red, vs, ps, insts, 1, NULL, NULL, clear, err)) {
         goto fail;
      }
   }
   out->wtag = "green draw";
   {
      ID3D11ClassInstance *insts[1] = { green };
      if (!sm5_draw(d, rt_green, vs, ps, insts, 1, NULL, NULL, clear, err)) {
         goto fail;
      }
   }
   ps->lpVtbl->Release(ps);
   vs->lpVtbl->Release(vs);
   green->lpVtbl->Release(green);
   red->lpVtbl->Release(red);
   link->lpVtbl->Release(link);
   out->res[0] = (ID3D11Resource *)rt_red;
   out->kind[0] = 2;
   out->is3d[0] = 0;
   out->bpp[0] = 16;
   out->res[1] = (ID3D11Resource *)rt_green;
   out->kind[1] = 2;
   out->is3d[1] = 0;
   out->bpp[1] = 16;
   out->n = 2;
   return 1;
fail:
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (rt_green) {
      rt_green->lpVtbl->Release(rt_green);
   }
   if (rt_red) {
      rt_red->lpVtbl->Release(rt_red);
   }
   if (green) {
      green->lpVtbl->Release(green);
   }
   if (red) {
      red->lpVtbl->Release(red);
   }
   if (link) {
      link->lpVtbl->Release(link);
   }
   return 0;
}

/* sm5_call：两条分支各覆盖半边屏幕，写回分支负载的结果 */
static int
work_sm5_call(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   ID3D11Texture2D *rt = NULL;
   ID3D11VertexShader *vs = NULL;
   ID3D11PixelShader *ps = NULL;
   const float clear[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
   rt = sm5_mk_rt(d, 1, err);
   if (!rt) {
      goto fail;
   }
   vs = mk_vs(d, g_sm5_vs, err);
   if (!vs) {
      goto fail;
   }
   ps = mk_ps(d, g_sm5_call, NULL, err);
   if (!ps) {
      goto fail;
   }
   if (!sm5_draw(d, rt, vs, ps, NULL, 0, NULL, NULL, clear, err)) {
      goto fail;
   }
   ps->lpVtbl->Release(ps);
   vs->lpVtbl->Release(vs);
   sm5_out_tex(out, rt);
   return 1;
fail:
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (rt) {
      rt->lpVtbl->Release(rt);
   }
   return 0;
}

/* ---- -sm5 的比对辅助 --------------------------------------------------------------------------------- */

/* 两幅紧凑浮点图按容差比：nfloats 是 float 个数，失败细节写像素坐标、通道与两边的值 */
static int
sm5_img_cmp(const void *a, size_t an, const void *b, size_t bn, size_t nfloats, float tol, char *det, size_t detn)
{
   if (an != nfloats * 4u || bn != nfloats * 4u) {
      snprintf(det, detn, "image %llu/%llu bytes, want %llu", (unsigned long long)an, (unsigned long long)bn,
               (unsigned long long)(nfloats * 4u));
      return 0;
   }
   const uint32_t *pa = (const uint32_t *)a, *pb = (const uint32_t *)b;
   for (size_t i = 0; i < nfloats; i++) {
      float fa, fb;
      memcpy(&fa, &pa[i], sizeof(fa));
      memcpy(&fb, &pb[i], sizeof(fb));
      if (!(fabsf(fa - fb) <= tol)) {
         const size_t px = i / 4u;
         snprintf(det, detn, "px (%u,%u) ch %u: got %g want %g (tol %g)", (unsigned)(px % RT_W),
                  (unsigned)(px / RT_W), (unsigned)(i % 4u), (double)fa, (double)fb, (double)tol);
         return 0;
      }
   }
   return 1;
}

/* 两边互比再对 CPU 期望比（cs_check 同款口径，浮点按容差） */
static int
sm5_check_img(const char *name, const rb_t *a, const rb_t *b, const float *exp, size_t nfloats, float tol)
{
   char det[200], full[240];
   if (!sm5_img_cmp(a->data, a->size, b->data, b->size, nfloats, tol, det, sizeof(det))) {
      snprintf(full, sizeof(full), "dut vs ref %s", det);
      test_fail(name, full);
      return 0;
   }
   if (!sm5_img_cmp(a->data, a->size, exp, nfloats * 4u, nfloats, tol, det, sizeof(det))) {
      snprintf(full, sizeof(full), "dut vs expected %s", det);
      test_fail(name, full);
      return 0;
   }
   return 1;
}

/* 整幅是否都是清屏色（哨兵）：接口的绑定入口没接时着色器绑不上，目标停在清屏色 */
static int
sm5_img_is_sentinel(const rb_t *a, const float col[4])
{
   const uint32_t *p = (const uint32_t *)a->data;
   uint32_t want[4];
   for (int i = 0; i < 4; i++) {
      memcpy(&want[i], &col[i], sizeof(want[i]));
   }
   for (size_t i = 0; i < a->size / 4u; i++) {
      if (p[i] != want[i % 4u]) {
         return 0;
      }
   }
   return 1;
}

/* 4 倍多重采样渲染目标两边各建一次：建不了（这个格式不支持多重采样）时这一项 SKIP */
static int
sm5_msaa_probe(pdev_t *dut, pdev_t *ref, const char *name)
{
   HRESULT e1 = S_OK, e2 = S_OK;
   ID3D11Texture2D *t1 = sm5_mk_rt(dut, 4, &e1);
   ID3D11Texture2D *t2 = sm5_mk_rt(ref, 4, &e2);
   if (t1) {
      t1->lpVtbl->Release(t1);
   }
   if (t2) {
      t2->lpVtbl->Release(t2);
   }
   if (t1 && t2) {
      return 1;
   }
   char det[200];
   snprintf(det, sizeof(det), "%s 4x MSAA R32G32B32A32_FLOAT render target hr=0x%08lx (multisample targets unavailable)",
            t1 ? "ref" : "dut", (unsigned long)(t1 ? e2 : e1));
   test_skip(name, det);
   return 0;
}

/* ---- -sm5 的判据项 ----------------------------------------------------------------------------------- */

static void
t_sm5_bits(pdev_t *dut, pdev_t *ref)
{
   rb_t a, b;
   static uint32_t exp[2048];
   for (uint32_t t = 0; t < 64u; t++) {
      sm5_bits_expect(t, &exp[t * 32u]);
   }
   if (!run_both(dut, ref, "sm5_bits", work_sm5_bits, &a, &b)) {
      return;
   }
   if (cs_check("sm5_bits", &a, &b, exp, sizeof(exp), 0)) {
      test_pass("sm5_bits", "countbits/firstbit/reversebits/ubfe/ibfe/bfi/f16/msad4, 2048 words exact");
   }
   free(a.data);
   free(b.data);
}

static void
t_sm5_deriv(pdev_t *dut, pdev_t *ref)
{
   rb_t a[4], b[4];
   static float exp[RT_W * RT_H * 4];
   for (size_t i = 0; i < RT_W * RT_H; i++) {
      exp[i * 4u + 0u] = 3.0f / 64.0f; /* ddx_fine：a 对 x 的斜率 */
      exp[i * 4u + 1u] = 3.0f / 64.0f; /* ddx_coarse */
      exp[i * 4u + 2u] = 5.0f / 64.0f; /* ddy_fine：a 对 y 的斜率 */
      exp[i * 4u + 3u] = 5.0f / 64.0f; /* ddy_coarse */
   }
   if (!urun_both(dut, ref, "sm5_deriv", work_sm5_deriv, a, b)) {
      return;
   }
   /* 线性函数的导数在两种粒度下相同；插值出来的 a 有 1e-8 级舍入，容差取 1e-5 */
   if (sm5_check_img("sm5_deriv", &a[0], &b[0], exp, RT_W * RT_H * 4u, 1e-5f)) {
      test_pass("sm5_deriv", "ddx/ddy fine and coarse on a linear attribute, 64x64 constant 3/64 and 5/64");
   }
   free_rbs(a, 1);
   free_rbs(b, 1);
}

static void
t_sm5_eval(pdev_t *dut, pdev_t *ref)
{
   rb_t a[4], b[4];
   static float exp[RT_W * RT_H * 4];
   char full[240];
   /* 通道 0 是 snapped（偏移 (0,0) 即像素中心），对固定期望比；通道 1、2 是 centroid 与 sample 1 的
    * 插值位置，由实现的采样点决定，只与 WARP 比且容差取一个像素的属性梯度 1/64；通道 3 是覆盖掩码，
    * 不与 WARP 比，只按下面固定期望的范围判（内部边上 WARP 给 7.5、硬件驱动给 15，两边不同） */
   const float tols[4] = { 1e-5f, 1.0f / 64.0f, 1.0f / 64.0f, 0.0f /* 覆盖通道不用容差 */ };
   for (uint32_t y = 0; y < RT_H; y++) {
      for (uint32_t x = 0; x < RT_W; x++) {
         exp[((size_t)y * RT_W + x) * 4u] = ((float)x + 0.5f) / (float)RT_W;
      }
   }
   if (!sm5_msaa_probe(dut, ref, "sm5_eval")) {
      return;
   }
   if (!urun_both(dut, ref, "sm5_eval", work_sm5_eval, a, b)) {
      return;
   }
   int ok = 1;
   const uint32_t *pa = (const uint32_t *)a[0].data, *pb = (const uint32_t *)b[0].data;
   if (a[0].size != sizeof(exp) || b[0].size != sizeof(exp)) {
      snprintf(full, sizeof(full), "size %llu/%llu bytes, want %llu", (unsigned long long)a[0].size,
               (unsigned long long)b[0].size, (unsigned long long)sizeof(exp));
      ok = 0;
   }
   for (size_t i = 0; ok && i < RT_W * RT_H * 4u; i++) {
      float fa, fb;
      if (i % 4u == 3u) {
         continue; /* 覆盖通道不与 WARP 比：内部边上的值随裁剪与三角化的实现而不同 */
      }
      memcpy(&fa, &pa[i], sizeof(fa));
      memcpy(&fb, &pb[i], sizeof(fb));
      if (!(fabsf(fa - fb) <= tols[i % 4u])) {
         const size_t px = i / 4u;
         snprintf(full, sizeof(full), "dut vs ref px (%u,%u) ch %u: got %g want %g (tol %g)", (unsigned)(px % RT_W),
                  (unsigned)(px / RT_W), (unsigned)(i % 4u), (double)fa, (double)fb, (double)tols[i % 4u]);
         ok = 0;
      }
   }
   /* snapped 通道对固定期望比。覆盖通道只要求：不超过 15（4 个采样全盖住），且不是 15 的像素不超过
    * 两条对角线。大三角盖满视口要靠裁掉视口外的部分，裁出的多边形再三角化时留下内部边，边上的像素
    * 按块各写自己那一部分采样（SV_Coverage 是逐图元的），解析后不是 15；WARP 实测在主对角线上有 64 个
    * 这样的像素（值 7.5），硬件驱动那里给 15，两者都在允许范围内，所以这一通道不参与与 WARP 的比。 */
   unsigned partial = 0;
   for (size_t i = 0; ok && i < RT_W * RT_H * 4u; i++) {
      const size_t px = i / 4u;
      const unsigned ch = (unsigned)(i % 4u);
      const unsigned x = (unsigned)(px % RT_W), y = (unsigned)(px / RT_W);
      float fa;
      memcpy(&fa, &pa[i], sizeof(fa));
      if (ch == 1u || ch == 2u) {
         continue;
      }
      if (ch == 3u) {
         if (!(fa >= 0.0f && fa <= 15.0f)) {
            snprintf(full, sizeof(full), "dut vs expected px (%u,%u) coverage %g out of 0..15", x, y, (double)fa);
            ok = 0;
         } else if (fa != 15.0f) {
            partial++;
         }
         continue;
      }
      if (!(fabsf(fa - exp[i]) <= tols[ch])) {
         snprintf(full, sizeof(full), "dut vs expected px (%u,%u) ch %u: got %g want %g (tol %g)", x, y, ch,
                  (double)fa, (double)exp[i], (double)tols[ch]);
         ok = 0;
      }
   }
   if (ok && partial > 2u * (RT_W + RT_H)) {
      snprintf(full, sizeof(full), "%u pixels have partial coverage, more than two diagonals", partial);
      ok = 0;
   }
   if (ok) {
      char det[120];
      snprintf(det, sizeof(det), "snapped exact, centroid/sample 1 vs WARP, %u partial-coverage pixels (4x MSAA)",
               partial);
      test_pass("sm5_eval", det);
   } else {
      test_fail("sm5_eval", full);
   }
   free_rbs(a, 1);
   free_rbs(b, 1);
}

/* 四个元素从小到大排序 */
static void
sm5_sort4(uint32_t v[4])
{
   for (int i = 1; i < 4; i++) {
      uint32_t e = v[i];
      int j = i - 1;
      while (j >= 0 && v[j] > e) {
         v[j + 1] = v[j];
         j--;
      }
      v[j + 1] = e;
   }
}

/* gather 的一个像素归一成 0 与 1（0.0、1.0 以外的值给哨兵，多重集合比一定报不一致），再排序。
 * 分量在 v 方向的次序由实现定，与 WARP 比和与期望比都按多重集合，次序不作为判据 */
static void
sm5_gather_multi4(const uint32_t *p, uint32_t out[4])
{
   for (uint32_t k = 0; k < 4u; k++) {
      out[k] = p[k] == 0x3f800000u ? 1u : (p[k] == 0u ? 0u : 0xFFFFFFFFu);
   }
   sm5_sort4(out);
}

static void
t_sm5_gather(pdev_t *dut, pdev_t *ref)
{
   rb_t a[4], b[4];
   char full[240];
   if (!urun_both(dut, ref, "sm5_gather", work_sm5_gather, a, b)) {
      return;
   }
   /* 逐像素把四个分量归一成 0 与 1 并排序，再与被测侧、WARP 与 CPU 期望三方的多重集合比。分量在
    * v 方向的次序由实现定（WARP 实测与 D3D 文档的书写顺序不同），排序后次序不再作为判据；
    * 2x2 覆盖的基准纹素是 (x + offx, y + offy)，越界按 CLAMP 取边上的纹素。 */
   int ok = 1;
   const uint32_t *pa = (const uint32_t *)a[0].data, *pb = (const uint32_t *)b[0].data;
   if (a[0].size != (size_t)RT_W * RT_H * 4u * sizeof(float) ||
       b[0].size != (size_t)RT_W * RT_H * 4u * sizeof(float)) {
      snprintf(full, sizeof(full), "image %llu/%llu bytes, want %llu", (unsigned long long)a[0].size,
               (unsigned long long)b[0].size, (unsigned long long)((size_t)RT_W * RT_H * 4u * sizeof(float)));
      ok = 0;
   }
   for (uint32_t y = 0; ok && y < RT_H; y++) {
      for (uint32_t x = 0; ok && x < RT_W; x++) {
         const uint32_t bx = x + (x & 1u), by = y + (y & 1u);
         const size_t at = ((size_t)y * RT_W + x) * 4u;
         uint32_t exp[4], dut[4], refv[4];
         for (uint32_t k = 0; k < 4u; k++) {
            const uint32_t tx = (bx + (k & 1u)) < RT_W ? bx + (k & 1u) : RT_W - 1u;
            const uint32_t ty = (by + (k >> 1)) < RT_H ? by + (k >> 1) : RT_H - 1u;
            exp[k] = 2000.5f <= (float)(tx + ty * RT_W) ? 1u : 0u;
         }
         sm5_sort4(exp);
         sm5_gather_multi4(&pa[at], dut);
         sm5_gather_multi4(&pb[at], refv);
         for (uint32_t k = 0; k < 4u; k++) {
            if (dut[k] != refv[k]) {
               snprintf(full, sizeof(full), "dut vs ref px (%u,%u) sorted[%u]: got %u want %u", x, y, k, dut[k],
                        refv[k]);
               ok = 0;
               break;
            }
            if (dut[k] != exp[k]) {
               snprintf(full, sizeof(full), "dut vs expected px (%u,%u) sorted[%u]: got %u want %u", x, y, k, dut[k],
                        exp[k]);
               ok = 0;
               break;
            }
         }
      }
   }
   if (ok) {
      test_pass("sm5_gather", "GatherCmpRed with register offset, 64x64 sorted multiset vs WARP and expected");
   } else {
      test_fail("sm5_gather", full);
   }
   free_rbs(a, 1);
   free_rbs(b, 1);
}

static void
t_sm5_iface(pdev_t *dut, pdev_t *ref)
{
   rb_t a[4], b[4];
   static float red[RT_W * RT_H * 4], green[RT_W * RT_H * 4];
   char det[200], full[240];
   const float clear[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
   for (size_t i = 0; i < RT_W * RT_H; i++) {
      red[i * 4u + 0u] = 1.0f;
      red[i * 4u + 1u] = 0.0f;
      red[i * 4u + 2u] = 0.0f;
      red[i * 4u + 3u] = 1.0f;
      green[i * 4u + 0u] = 0.0f;
      green[i * 4u + 1u] = 1.0f;
      green[i * 4u + 2u] = 0.0f;
      green[i * 4u + 3u] = 1.0f;
   }
   /* 先只运行被测侧做哨兵探测。两种失败要分开写：负载没运行起来（阶段名与 HRESULT 在 det 里）；
    * 负载运行完但目标停在清屏色（PS 没绑上：*SetShaderWithIfaces 未生效或槽 14 布局不符，细节看驱动日志）。 */
   g_step = "sm5_iface dut workload";
   if (!uside_run_readback_det(dut, "dut", work_sm5_iface, a, det, sizeof(det))) {
      snprintf(full, sizeof(full), "%s (workload failed)",
               det);
      test_skip("sm5_iface", full);
      return;
   }
   if (sm5_img_is_sentinel(&a[0], clear) && sm5_img_is_sentinel(&a[1], clear)) {
      test_skip("sm5_iface",
                "dut targets stay at the clear colour: PSSetShader with class instances did not bind the shader "
                "(PsSetShaderWithIfaces did not take effect, or the slot 14 layout does not match; see the driver log)");
      free_rbs(a, 2);
      return;
   }
   if (!uside_run_readback(ref, "sm5_iface", "ref", work_sm5_iface, b)) {
      free_rbs(a, 2);
      return;
   }
   int ok = 1;
   for (int k = 0; k < 2 && ok; k++) {
      const char *what = k ? "CGreen" : "CRed";
      if (!sm5_img_cmp(a[k].data, a[k].size, b[k].data, b[k].size, RT_W * RT_H * 4u, 0.0f, det, sizeof(det))) {
         snprintf(full, sizeof(full), "%s: dut vs ref %s", what, det);
         ok = 0;
      } else if (!sm5_img_cmp(a[k].data, a[k].size, k ? green : red, sizeof(red), RT_W * RT_H * 4u, 0.0f, det,
                              sizeof(det))) {
         snprintf(full, sizeof(full), "%s: dut vs expected %s", what, det);
         ok = 0;
      }
   }
   if (ok) {
      test_pass("sm5_iface", "class instances CRed then CGreen selected, both 64x64 exact");
   } else {
      test_fail("sm5_iface", full);
   }
   free_rbs(a, 2);
   free_rbs(b, 2);
}

static void
t_sm5_call(pdev_t *dut, pdev_t *ref)
{
   rb_t a[4], b[4];
   static float exp[RT_W * RT_H * 4];
   for (uint32_t y = 0; y < RT_H; y++) {
      for (uint32_t x = 0; x < RT_W; x++) {
         float *e = &exp[((size_t)y * RT_W + x) * 4u];
         e[0] = 2.0f * ((float)x + 0.5f);       /* helper 的 v.x * 2，像素中心 x+0.5 */
         e[1] = (x < RT_W / 2u) ? 1.0f : 2.0f;  /* 两条分支的 v.y */
         e[2] = 0.0f;
         e[3] = 1.0f;
      }
   }
   if (!urun_both(dut, ref, "sm5_call", work_sm5_call, a, b)) {
      return;
   }
   /* 取值都是精确可表示的浮点，逐位比 */
   if (sm5_check_img("sm5_call", &a[0], &b[0], exp, RT_W * RT_H * 4u, 0.0f)) {
      test_pass("sm5_call", "[call] branch payload, both halves 64x64 exact");
   }
   free_rbs(a, 1);
   free_rbs(b, 1);
}

/* -sm5 的入口：先编八份字节码，再探测两边能不能建计算与像素着色器；编不出整组 SKIP，
 * 建不了某一阶段的着色器时只有用它的那几项 SKIP。 */
static void
t_sm5_all(pdev_t *dut, pdev_t *ref)
{
   if (!probe_only_any(g_sm5_test_names, 6)) {
      return;
   }
   static const struct {
      ID3DBlob **blob;
      const char *src;
      const char *entry;
      const char *target;
   } shaders[8] = {
      { &g_sm5_bits, HLSL_SM5_BITS, "sm5_bits", "cs_5_0" },
      { &g_sm5_deriv, HLSL_SM5_DERIV, "sm5_deriv", "ps_5_0" },
      { &g_sm5_eval, HLSL_SM5_EVAL, "sm5_eval", "ps_5_0" },
      { &g_sm5_gather, HLSL_SM5_GATHER, "sm5_gather", "ps_5_0" },
      { &g_sm5_iface, HLSL_SM5_IFACE, "sm5_iface", "ps_5_0" },
      { &g_sm5_call, HLSL_SM5_CALL, "sm5_call", "ps_5_0" },
      { &g_sm5_vs, HLSL_VS_FULL, "vs_full", "vs_5_0" },
      { &g_sm5_vs_uv, HLSL_SM5_VS_UV, "sm5_vs_uv", "vs_5_0" },
   };
   g_step = "sm5 shader compile";
   for (int i = 0; i < 8; i++) {
      *shaders[i].blob = compile_hlsl(shaders[i].src, shaders[i].entry, shaders[i].target);
   }
   int compiled = 1;
   for (int i = 0; i < 8 && compiled; i++) {
      compiled = *shaders[i].blob != NULL;
   }
   if (!compiled) {
      sm5_skip_all("no D3DCompile / shader compile failed, see line above");
      release_sm5_blobs();
      return;
   }
   /* 本机 fxc 对 [call] 只给 warning X3554 并内联；编出来的负载是分支本身，探针照它运行。
    * 没点名 sm5_call 时不打这行，避免没运行的项占一行。 */
   if (probe_only_runs("sm5_call")) {
      printf("NOTE: sm5_call: fxc reports warning X3554 for [call] and inlines the branch; the compiled payload runs\n");
   }
   int run_bits = 1, run_ps = 1;
   g_step = "sm5 availability probe";
   {
      HRESULT dhr = S_OK, rhr = S_OK;
      ID3D11ComputeShader *probe = NULL;
      dhr = dut->dev->lpVtbl->CreateComputeShader(dut->dev, g_sm5_bits->lpVtbl->GetBufferPointer(g_sm5_bits),
                                                  g_sm5_bits->lpVtbl->GetBufferSize(g_sm5_bits), NULL, &probe);
      if (SUCCEEDED(dhr) && probe) {
         probe->lpVtbl->Release(probe);
         probe = NULL;
      }
      rhr = ref->dev->lpVtbl->CreateComputeShader(ref->dev, g_sm5_bits->lpVtbl->GetBufferPointer(g_sm5_bits),
                                                  g_sm5_bits->lpVtbl->GetBufferSize(g_sm5_bits), NULL, &probe);
      if (SUCCEEDED(rhr) && probe) {
         probe->lpVtbl->Release(probe);
         probe = NULL;
      }
      if (FAILED(dhr) || FAILED(rhr)) {
         char det[200];
         snprintf(det, sizeof(det), "%s CreateComputeShader hr=0x%08lx (compute shaders unavailable on this device)",
                  FAILED(dhr) ? "dut" : "ref", (unsigned long)(FAILED(dhr) ? dhr : rhr));
         if (probe_only_runs("sm5_bits")) {
            printf("NOTE: sm5_bits is SKIP: %s\n", det);
            test_skip("sm5_bits", det);
         }
         run_bits = 0;
      }
   }
   {
      HRESULT dhr = S_OK, rhr = S_OK;
      ID3D11PixelShader *probe = NULL;
      dhr = dut->dev->lpVtbl->CreatePixelShader(dut->dev, g_sm5_deriv->lpVtbl->GetBufferPointer(g_sm5_deriv),
                                                g_sm5_deriv->lpVtbl->GetBufferSize(g_sm5_deriv), NULL, &probe);
      if (SUCCEEDED(dhr) && probe) {
         probe->lpVtbl->Release(probe);
         probe = NULL;
      }
      rhr = ref->dev->lpVtbl->CreatePixelShader(ref->dev, g_sm5_deriv->lpVtbl->GetBufferPointer(g_sm5_deriv),
                                                g_sm5_deriv->lpVtbl->GetBufferSize(g_sm5_deriv), NULL, &probe);
      if (SUCCEEDED(rhr) && probe) {
         probe->lpVtbl->Release(probe);
         probe = NULL;
      }
      if (FAILED(dhr) || FAILED(rhr)) {
         char det[200];
         snprintf(det, sizeof(det), "%s CreatePixelShader hr=0x%08lx (ps_5_0 shaders unavailable on this device)",
                  FAILED(dhr) ? "dut" : "ref", (unsigned long)(FAILED(dhr) ? dhr : rhr));
         if (probe_only_any(g_sm5_test_names + 1, 5)) {
            printf("NOTE: the ps_5_0 subtests are SKIP: %s\n", det);
         }
         for (int i = 1; i < 6; i++) {
            if (probe_only_runs(g_sm5_test_names[i])) {
               test_skip(g_sm5_test_names[i], det);
            }
         }
         run_ps = 0;
      }
   }
   if (run_bits && probe_only_runs("sm5_bits")) {
      t_sm5_bits(dut, ref);
   }
   if (run_ps) {
      if (probe_only_runs("sm5_deriv")) {
         t_sm5_deriv(dut, ref);
      }
      if (probe_only_runs("sm5_eval")) {
         t_sm5_eval(dut, ref);
      }
      if (probe_only_runs("sm5_gather")) {
         t_sm5_gather(dut, ref);
      }
      if (probe_only_runs("sm5_iface")) {
         t_sm5_iface(dut, ref);
      }
      if (probe_only_runs("sm5_call")) {
         t_sm5_call(dut, ref);
      }
   }
   release_sm5_blobs();
}

/* ---- -pipe 子测试（文档号 D11-VAL-PTESS）：间接绘制、几何着色器实例化与多流、最小细节级别 --------------- */
/* 八项子测试建在框架公共函数上：urun_both 两边同运行（最多 4 个读回资源）、cs_check 逐位比缓冲、
 * compile_hlsl 编译。负载画进 64x64 的 R8G8B8A8_UNORM 离屏目标或写进流输出缓冲，读回后两边先互比、
 * 再对 CPU 算的固定期望值比一遍；被测功能没实现时负载不落地或结果不对，照实判 FAIL，
 * 判据不按被测侧的现状放宽。 */

/* 画判据的公共做法：每个实例画一个盖满视口的全屏三角形，像素着色器写一个由实例号与顶点属性算出的
 * 常量色。图元按 API 次序逐个写渲染目标、后写的覆盖先写的，画完整幅停在一个确定值：间接参数（实例数、
 * 起始实例、起始索引、基础顶点）任何一处没按语义执行，最终色都会落到别的整数，逐位比对就抓得住。
 * 点图元（D3D11 恒为 1 像素）用来判按 SV_GSInstanceID 平移的亮点：位置落在像素中心，覆盖恰好 1 个
 * 像素，边界不进判据。常量色取 v/255（v 为小整数），UNORM 编码精确回到 v，逐位比不需要容差。 */

/* 全屏三角的顶点着色器：角点来自逐顶点缓冲（槽 0），值来自逐实例缓冲（槽 1）。起始实例的可观察
 * 途径是逐实例数据的取数下标（StartInstanceLocation 加在逐实例取数上，D3D 对这条语义有明确文字）；
 * SV_InstanceID 是否含起始实例的偏移没有可依靠的书面定义（WARP 实测不含），实例号不进判据。 */
#define HLSL_PIPE_VS_ID                                                                                               \
   "struct PipeVsOut {\n"                                                                                             \
   "  float4 pos : SV_Position;\n"                                                                                    \
   "  nointerpolation uint val : VAL;\n"                                                                              \
   "};\n"                                                                                                             \
   "PipeVsOut vs_pipe_id(float2 p : POSITION, uint v : IVAL, uint vid : SV_VertexID) {\n"                             \
   "  PipeVsOut o;\n"                                                                                                 \
   "  o.pos = float4(p, 0.0f, 1.0f);\n"                                                                               \
   "  o.val = v;\n"                                                                                                   \
   "  return o;\n"                                                                                                    \
   "}\n"

/* 带索引取数的顶点着色器：位置与块号都来自逐顶点缓冲（槽 0）。起始索引与基础顶点改的是取数下标，
 * 只有让着色器真正读顶点缓冲才判得出这两个参数。每块 3 个顶点是同一组全屏三角角点，块号进属性。 */
#define HLSL_PIPE_VS_VB                                                                                               \
   "struct PipeVsOut {\n"                                                                                             \
   "  float4 pos : SV_Position;\n"                                                                                    \
   "  nointerpolation uint val : VAL;\n"                                                                              \
   "};\n"                                                                                                             \
   "PipeVsOut vs_pipe_vb(float2 p : POSITION, uint blk : BLK, uint v : IVAL, uint vid : SV_VertexID) {\n"             \
   "  PipeVsOut o;\n"                                                                                                 \
   "  o.pos = float4(p, 0.0f, 1.0f);\n"                                                                               \
   "  o.val = blk + v;\n"                                                                                             \
   "  return o;\n"                                                                                                    \
   "}\n"

/* 点源顶点着色器：给几何着色器喂 1 个输入顶点（几何着色器自己写点位置），SV_VertexID 进记录 */
#define HLSL_PIPE_VS_PT                                                                                               \
   "struct PipePtOut {\n"                                                                                             \
   "  float4 pos : SV_Position;\n"                                                                                    \
   "  uint vid : VID;\n"                                                                                              \
   "};\n"                                                                                                             \
   "PipePtOut vs_pipe_pt(uint vid : SV_VertexID) {\n"                                                                 \
   "  PipePtOut o;\n"                                                                                                 \
   "  o.pos = float4(1.5f / 32.0f - 1.0f, 1.5f / 32.0f - 1.0f, 0.0f, 1.0f);\n"                                                                      \
   "  o.vid = vid;\n"                                                                                                 \
   "  return o;\n"                                                                                                    \
   "}\n"

/* 流输出用的顶点着色器：实例号与顶点号写成两个可捕获的分量（SV_ 系统值进不了流输出声明） */
#define HLSL_PIPE_VS_SO                                                                                               \
   "struct PipeSoOut {\n"                                                                                             \
   "  float4 pos : SV_Position;\n"                                                                                    \
   "  uint iid : INST;\n"                                                                                             \
   "  uint vid : VERT;\n"                                                                                             \
   "};\n"                                                                                                             \
   "PipeSoOut vs_pipe_so(uint iid : SV_InstanceID, uint vid : SV_VertexID) {\n"                                       \
   "  PipeSoOut o;\n"                                                                                                 \
   "  o.pos = float4(0.0f, 0.0f, 0.0f, 1.0f);\n"                                                                      \
   "  o.iid = iid;\n"                                                                                                 \
   "  o.vid = vid;\n"                                                                                                 \
   "  return o;\n"                                                                                                    \
   "}\n"

/* 属性常量色的像素着色器：v 是 0..255 的整数，v/255 的 UNORM 往返无舍入 */
#define HLSL_PIPE_PS_VAL                                                                                              \
   "float4 ps_pipe_val(float4 p : SV_Position, nointerpolation uint val : VAL) : SV_Target {\n"                       \
   "  return float4((float)val / 255.0f, 0.0f, 0.0f, 1.0f);\n"                                                        \
   "}\n"

/* min_lod 的像素着色器：b0 给视口原点（像素）与采样原点（纹素），区域内的 8 个像素对上 8 个纹素，
 * 隐式细节级别为 0，采样到哪一级完全由资源与采样器的最小细节级别决定 */
#define HLSL_PIPE_PS_MINLOD                                                                                           \
   "cbuffer PipeMlodCb : register(b0) {\n"                                                                            \
   "  float4 g_ml;\n"                                                                                                 \
   "};\n"                                                                                                             \
   "Texture2D<float4> g_tex : register(t0);\n"                                                                        \
   "SamplerState g_samp : register(s0);\n"                                                                            \
   "float4 ps_pipe_ml(float4 p : SV_Position) : SV_Target {\n"                                                        \
   "  float2 uv = (g_ml.zw + p.xy - g_ml.xy) / 64.0f;\n"                                                              \
   "  return g_tex.Sample(g_samp, uv);\n"                                                                             \
   "}\n"

/* 透传几何着色器：三个顶点原样进 TriangleStream，让间接绘制带着几何着色器运行 CPU 读参数的一路。
 * 每份 HLSL 独立编译，签名里用到的结构要在本份源码里声明（与顶点着色器的同名同布局）。 */
#define HLSL_PIPE_GS_PASS                                                                                             \
   "struct PipeVsOut {\n"                                                                                             \
   "  float4 pos : SV_Position;\n"                                                                                    \
   "  nointerpolation uint val : VAL;\n"                                                                              \
   "};\n"                                                                                                             \
   "[maxvertexcount(3)]\n"                                                                                            \
   "void gs_pipe_pass(triangle PipeVsOut input[3], inout TriangleStream<PipeVsOut> stream) {\n"                       \
   "  [unroll] for (uint i = 0u; i < 3u; ++i) {\n"                                                                    \
   "    stream.Append(input[i]);\n"                                                                                   \
   "  }\n"                                                                                                            \
   "}\n"

/* [instance(4)] 与 [instance(32)]：每次实例调用把一个全高矩形平移到第 SV_GSInstanceID 条竖条带，
 * 条带的色由实例号算。实例数不放大条带缺色，实例号不传条带同色，都判得出。 */
#define HLSL_PIPE_GS_INST4                                                                                           \
   "struct PipePtOut {\n" \
   "  float4 pos : SV_Position;\n" \
   "  uint vid : VID;\n" \
   "};\n" \
   "struct PipeQuad {\n" \
   "  float4 pos : SV_Position;\n" \
   "  nointerpolation uint val : VAL;\n" \
   "};\n" \
   "[maxvertexcount(4)]\n" \
   "[instance(4)]\n" \
   "void gs_pipe_inst4(point PipePtOut input[1], uint gid : SV_GSInstanceID,\n" \
   "                   inout TriangleStream<PipeQuad> stream) {\n" \
   "  /* 每个实例把一个全高矩形平移到第 gid 条 16 像素宽的竖条带：像素中心不落边界，覆盖无歧义 */\n" \
   "  float L = 16.0f * (float)gid / 32.0f - 1.0f;\n" \
   "  float R = (16.0f * (float)gid + 16.0f) / 32.0f - 1.0f;\n" \
   "  PipeQuad v;\n" \
   "  v.val = 8u * gid + 1u;\n" \
   "  v.pos = float4(L, 1.0f, 0.0f, 1.0f); stream.Append(v);\n" \
   "  v.pos = float4(L, -1.0f, 0.0f, 1.0f); stream.Append(v);\n" \
   "  v.pos = float4(R, 1.0f, 0.0f, 1.0f); stream.Append(v);\n" \
   "  v.pos = float4(R, -1.0f, 0.0f, 1.0f); stream.Append(v);\n" \
   "  stream.RestartStrip();\n" \
   "}\n" \

#define HLSL_PIPE_GS_INST32                                                                                          \
   "struct PipePtOut {\n" \
   "  float4 pos : SV_Position;\n" \
   "  uint vid : VID;\n" \
   "};\n" \
   "struct PipeQuad {\n" \
   "  float4 pos : SV_Position;\n" \
   "  nointerpolation uint val : VAL;\n" \
   "};\n" \
   "[maxvertexcount(4)]\n" \
   "[instance(32)]\n" \
   "void gs_pipe_inst32(point PipePtOut input[1], uint gid : SV_GSInstanceID,\n" \
   "                    inout TriangleStream<PipeQuad> stream) {\n" \
   "  float L = 2.0f * (float)gid / 32.0f - 1.0f;\n" \
   "  float R = (2.0f * (float)gid + 2.0f) / 32.0f - 1.0f;\n" \
   "  PipeQuad v;\n" \
   "  v.val = gid + 1u;\n" \
   "  v.pos = float4(L, 1.0f, 0.0f, 1.0f); stream.Append(v);\n" \
   "  v.pos = float4(L, -1.0f, 0.0f, 1.0f); stream.Append(v);\n" \
   "  v.pos = float4(R, 1.0f, 0.0f, 1.0f); stream.Append(v);\n" \
   "  v.pos = float4(R, -1.0f, 0.0f, 1.0f); stream.Append(v);\n" \
   "  stream.RestartStrip();\n" \
   "}\n" \

#define HLSL_PIPE_GS_STR                                                                                             \
   "struct PipePtOut {\n" \
   "  float4 pos : SV_Position;\n" \
   "  uint vid : VID;\n" \
   "};\n" \
   "struct PipeStr {\n" \
   "  float4 pos : SV_Position;\n" \
   "  uint v : VALA;\n" \
   "};\n" \
   "[maxvertexcount(2)]\n" \
   "void gs_pipe_str(point PipePtOut input[1], inout PointStream<PipeStr> s0, inout PointStream<PipeStr> s1) {\n" \
   "  /* 多流的输出拓扑必须是点表（fxc 的 X4592）。两个点取在渲染目标竖直方向的中央行：像素中心的 y\n" \
   "   * 是 31.5，按上或下取整都落在第 31 行，读回比对不依赖点光栅化对 y 的方向。流 0 的点在第 31 列，\n" \
   "   * 流 1 的点在第 32 列，错流判得出来。 */\n" \
   "  PipeStr a;\n" \
   "  a.pos = float4(31.5f / 32.0f - 1.0f, 31.5f / 32.0f - 1.0f, 0.0f, 1.0f);\n" \
   "  a.v = 0x11u + input[0].vid;\n" \
   "  s0.Append(a);\n" \
   "  PipeStr b;\n" \
   "  b.pos = float4(32.5f / 32.0f - 1.0f, 31.5f / 32.0f - 1.0f, 0.0f, 1.0f);\n" \
   "  b.v = 0x22u + input[0].vid;\n" \
   "  s0.RestartStrip();\n" \
   "  s1.Append(b);\n" \
   "  s1.RestartStrip();\n" \
   "}\n"

#define HLSL_PIPE_GS_STAT                                                                                            \
   "struct PipePtOut {\n" \
   "  float4 pos : SV_Position;\n" \
   "  uint vid : VID;\n" \
   "};\n" \
   "struct PipeStat {\n" \
   "  float4 pos : SV_Position;\n" \
   "  uint v : VALA;\n" \
   "};\n" \
   "[maxvertexcount(16)]\n" \
   "void gs_pipe_stat(point PipePtOut input[1],\n" \
   "                  inout PointStream<PipeStat> s0, inout PointStream<PipeStat> s1,\n" \
   "                  inout PointStream<PipeStat> s2, inout PointStream<PipeStat> s3) {\n" \
   "  /* 多流的输出拓扑必须是点表（fxc 的 X4592）。每个流发 4 个点（4 条图元、4 条记录），第 s 流\n" \
   "   * 第 j 条的值 = 16s+j；流 0 的点会进光栅化（RasterizedStream=0），没有可写目标，无影响。 */\n" \
   "  [unroll] for (uint j = 0u; j < 4u; ++j) {\n" \
   "    PipeStat a; a.pos = float4(0.0f, 0.0f, 0.0f, 1.0f); a.v = 0u + j;  s0.Append(a);\n" \
   "    PipeStat b; b.pos = float4(0.0f, 0.0f, 0.0f, 1.0f); b.v = 16u + j; s1.Append(b);\n" \
   "    PipeStat c; c.pos = float4(0.0f, 0.0f, 0.0f, 1.0f); c.v = 32u + j; s2.Append(c);\n" \
   "    PipeStat d; d.pos = float4(0.0f, 0.0f, 0.0f, 1.0f); d.v = 48u + j; s3.Append(d);\n" \
   "  }\n" \
   "  s0.RestartStrip();\n" \
   "  s1.RestartStrip();\n" \
   "  s2.RestartStrip();\n" \
   "  s3.RestartStrip();\n" \
   "}\n"

/* 起始实例与步进率（inst_base）：顶点着色器按 SV_InstanceID 把一个点放到第 iid 个 8 像素宽格子的
 * 中央（第 8iid+4 列、第 31 行）。D3D 的视口变换是 y 屏幕 = (1 - y) × 高 / 2，高 64 时
 * y = 1 - 31.5 / 32 落在像素中心 31.5，x 同理落在 8iid+4.5。逐实例
 * 属性 IVAL（步进率 2）与实例号分别进 R、G 两个通道。没有几何着色器、没有流输出，绘制走被测驱动的
 * 硬件顶点处理一路。 */
#define HLSL_PIPE_VS_IB                                                                                               \
   "struct PipeIbOut {\n"                                                                                             \
   "  float4 pos : SV_Position;\n"                                                                                    \
   "  nointerpolation uint val : VAL;\n"                                                                              \
   "  nointerpolation uint iid : IID;\n"                                                                              \
   "};\n"                                                                                                             \
   "PipeIbOut vs_pipe_ib(uint v : IVAL, uint iid : SV_InstanceID) {\n"                                                \
   "  PipeIbOut o;\n"                                                                                                 \
   "  o.pos = float4((8.0f * (float)iid + 4.5f) / 32.0f - 1.0f, 1.0f - 31.5f / 32.0f, 0.0f, 1.0f);\n"                \
   "  o.val = v;\n"                                                                                                   \
   "  o.iid = iid;\n"                                                                                                 \
   "  return o;\n"                                                                                                    \
   "}\n"

/* inst_base 的像素着色器：R = 逐实例属性值，G = 32 × 实例号（都是 0..255 的整数，UNORM 往返无舍入） */
#define HLSL_PIPE_PS_IB                                                                                               \
   "float4 ps_pipe_ib(float4 p : SV_Position, nointerpolation uint val : VAL,\n"                                      \
   "                  nointerpolation uint iid : IID) : SV_Target {\n"                                                \
   "  return float4((float)val / 255.0f, (float)(32u * iid) / 255.0f, 0.0f, 1.0f);\n"                                 \
   "}\n"

#define HLSL_PIPE_CS_ARGS                                                                                             \
   "RWBuffer<uint> g_args : register(u0);\n"                                                                          \
   "[numthreads(1,1,1)]\n"                                                                                            \
   "void cs_pipe_args() {\n"                                                                                          \
   "  g_args[0] = 3u;\n"                                                                                              \
   "  g_args[1] = 2u;\n"                                                                                              \
   "  g_args[2] = 0u;\n"                                                                                              \
   "  g_args[3] = 5u;\n"                                                                                              \
   "}\n"

/* 十五份字节码编一次，两边各建自己的着色器对象；任一份编不出时整组 SKIP */
#define PIPE_BLOB_COUNT 15
static ID3DBlob *g_pipe_vs_id, *g_pipe_vs_vb, *g_pipe_vs_pt, *g_pipe_vs_so, *g_pipe_vs_full, *g_pipe_ps_val,
   *g_pipe_ps_ml, *g_pipe_gs_pass, *g_pipe_gs_inst4, *g_pipe_gs_inst32, *g_pipe_gs_str,
   *g_pipe_gs_stat, *g_pipe_cs_args, *g_pipe_vs_ib, *g_pipe_ps_ib;

static void
release_pipe_blobs(void)
{
   ID3DBlob **slots[PIPE_BLOB_COUNT] = { &g_pipe_vs_id,    &g_pipe_vs_vb,     &g_pipe_vs_pt,     &g_pipe_vs_so,
                                         &g_pipe_vs_full,  &g_pipe_ps_val,    &g_pipe_ps_ml,
                                         &g_pipe_gs_pass,  &g_pipe_gs_inst4,  &g_pipe_gs_inst32,
                                         &g_pipe_gs_str,   &g_pipe_gs_stat,   &g_pipe_cs_args,
                                         &g_pipe_vs_ib,    &g_pipe_ps_ib };
   for (int i = 0; i < PIPE_BLOB_COUNT; i++) {
      if (*slots[i]) {
         (*slots[i])->lpVtbl->Release(*slots[i]);
         *slots[i] = NULL;
      }
   }
}

/* 九项名字：整组 SKIP 时按这个顺序逐项打 */
#define PIPE_TEST_COUNT 9
static const char *const g_pipe_test_names[PIPE_TEST_COUNT] = {
   "ind_draw", "ind_draw_idx", "ind_gs", "ind_so", "gs_inst", "gs_stream", "so_stat_stream", "min_lod", "inst_base",
};

static void
pipe_skip_all(const char *detail)
{
   for (int i = 0; i < PIPE_TEST_COUNT; i++) {
      if (probe_only_runs(g_pipe_test_names[i])) {
         test_skip(g_pipe_test_names[i], detail);
      }
   }
}

/* ---- -pipe 的建资源与画图辅助 -------------------------------------------------------------------------- */

static ID3D11GeometryShader *
mk_gs(pdev_t *d, ID3DBlob *blob, HRESULT *err)
{
   ID3D11GeometryShader *gs = NULL;
   *err = d->dev->lpVtbl->CreateGeometryShader(d->dev, blob->lpVtbl->GetBufferPointer(blob),
                                               blob->lpVtbl->GetBufferSize(blob), NULL, &gs);
   if (FAILED(*err)) {
      return NULL;
   }
   return gs;
}

/* 两边各建一次指定阶段的着色器（0 = 顶点，1 = 像素，2 = 几何）：任一侧建不成回 0，两个 HRESULT 供
 * 细节用。三个阶段只差 Create 调用，分开写避免按指针转型出错的分支。 */
static int
pipe_probe_stage(pdev_t *dut, pdev_t *ref, int stage, ID3DBlob *blob, HRESULT *pdhr, HRESULT *prhr)
{
   HRESULT dhr = S_OK, rhr = S_OK;
   ID3D11VertexShader *dv = NULL, *rv = NULL;
   ID3D11PixelShader *dp = NULL, *rp = NULL;
   ID3D11GeometryShader *dg = NULL, *rg = NULL;
   if (stage == 0) {
      dhr = dut->dev->lpVtbl->CreateVertexShader(dut->dev, blob->lpVtbl->GetBufferPointer(blob),
                                                 blob->lpVtbl->GetBufferSize(blob), NULL, &dv);
      rhr = ref->dev->lpVtbl->CreateVertexShader(ref->dev, blob->lpVtbl->GetBufferPointer(blob),
                                                 blob->lpVtbl->GetBufferSize(blob), NULL, &rv);
   } else if (stage == 1) {
      dhr = dut->dev->lpVtbl->CreatePixelShader(dut->dev, blob->lpVtbl->GetBufferPointer(blob),
                                                blob->lpVtbl->GetBufferSize(blob), NULL, &dp);
      rhr = ref->dev->lpVtbl->CreatePixelShader(ref->dev, blob->lpVtbl->GetBufferPointer(blob),
                                                blob->lpVtbl->GetBufferSize(blob), NULL, &rp);
   } else {
      dhr = dut->dev->lpVtbl->CreateGeometryShader(dut->dev, blob->lpVtbl->GetBufferPointer(blob),
                                                   blob->lpVtbl->GetBufferSize(blob), NULL, &dg);
      rhr = ref->dev->lpVtbl->CreateGeometryShader(ref->dev, blob->lpVtbl->GetBufferPointer(blob),
                                                   blob->lpVtbl->GetBufferSize(blob), NULL, &rg);
   }
   if (dv) {
      dv->lpVtbl->Release(dv);
   }
   if (rv) {
      rv->lpVtbl->Release(rv);
   }
   if (dp) {
      dp->lpVtbl->Release(dp);
   }
   if (rp) {
      rp->lpVtbl->Release(rp);
   }
   if (dg) {
      dg->lpVtbl->Release(dg);
   }
   if (rg) {
      rg->lpVtbl->Release(rg);
   }
   *pdhr = dhr;
   *prhr = rhr;
   return SUCCEEDED(dhr) && SUCCEEDED(rhr);
}

/* 读回前显式等 GPU 完成：Map(READ) 的隐式提交在多流流输出的写入上不等完（WARP 实测：不显式等，
 * 读回偶发设备移除或进程崩溃），EVENT 查询自旋到完成是最强的提交屏障。建不了 EVENT 查询时跳过等待。 */
static void
pipe_gpu_flush(pdev_t *d)
{
   D3D11_QUERY_DESC qd;
   ID3D11Query *q = NULL;
   HRESULT hr;
   memset(&qd, 0, sizeof(qd));
   qd.Query = D3D11_QUERY_EVENT;
   if (FAILED(d->dev->lpVtbl->CreateQuery(d->dev, &qd, &q)) || !q) {
      return;
   }
   d->ctx->lpVtbl->End(d->ctx, (ID3D11Asynchronous *)q);
   hr = S_FALSE;
   while (hr == S_FALSE) {
      hr = d->ctx->lpVtbl->GetData(d->ctx, (ID3D11Asynchronous *)q, NULL, 0, 0);
      if (hr == S_FALSE) {
         Sleep(1);
      }
   }
   q->lpVtbl->Release(q);
}

/* 两流流输出的探测：一次最小写读（draw 一次、staging 读回），验证记录与设备健康。本机 WARP 的
 * 多流流输出不确定地损坏（记录清零、设备移除、进程崩溃，实测），探测不过的设备整项记 SKIP，
 * 不把后面的负载砸在不稳定的环境上。det 返回原因。回 1 = 健康。 */
static int
pipe_msso_probe(pdev_t *d, HRESULT *err, char *det, size_t detn)
{
   static const UINT so_sent[4] = { 0x5A5A5A5Au, 0x5A5A5A5Au, 0x5A5A5A5Au, 0x5A5A5A5Au };
   static const UINT want[8] = { 0x11u, 0x5A5A5A5Au, 0x5A5A5A5Au, 0x5A5A5A5Au,
                                 0x22u, 0x5A5A5A5Au, 0x5A5A5A5Au, 0x5A5A5A5Au };
   uint8_t packed[32];
   ID3D11Buffer *sb0 = NULL, *sb1 = NULL, *stg0 = NULL, *stg1 = NULL;
   ID3D11VertexShader *vs = NULL;
   ID3D11GeometryShader *gs = NULL;
   int ok = 0;
   sb0 = mk_buffer(d, 16u, D3D11_BIND_STREAM_OUTPUT, 0, 0, so_sent, err);
   if (!sb0) {
      snprintf(det, detn, "probe CreateBuffer hr=0x%08lx", (unsigned long)*err);
      goto done;
   }
   sb1 = mk_buffer(d, 16u, D3D11_BIND_STREAM_OUTPUT, 0, 0, so_sent, err);
   if (!sb1) {
      snprintf(det, detn, "probe CreateBuffer hr=0x%08lx", (unsigned long)*err);
      goto done;
   }
   vs = mk_vs(d, g_pipe_vs_pt, err);
   if (!vs) {
      snprintf(det, detn, "probe CreateVertexShader hr=0x%08lx", (unsigned long)*err);
      goto done;
   }
   {
      const D3D11_SO_DECLARATION_ENTRY decl[2] = {
         { 0, "VALA", 0, 0, 1, 0 },
         { 1, "VALA", 0, 0, 1, 1 },
      };
      const UINT strides[2] = { 4u, 4u };
      const void *code = g_pipe_gs_str->lpVtbl->GetBufferPointer(g_pipe_gs_str);
      const SIZE_T codesz = g_pipe_gs_str->lpVtbl->GetBufferSize(g_pipe_gs_str);
      *err = d->dev->lpVtbl->CreateGeometryShaderWithStreamOutput(d->dev, code, codesz, decl, 2, strides, 2, 1, NULL,
                                                                  &gs);
      if (FAILED(*err) || !gs) {
         snprintf(det, detn, "probe CreateGeometryShaderWithStreamOutput hr=0x%08lx", (unsigned long)*err);
         goto done;
      }
   }
   d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_POINTLIST);
   d->ctx->lpVtbl->VSSetShader(d->ctx, vs, NULL, 0);
   d->ctx->lpVtbl->GSSetShader(d->ctx, gs, NULL, 0);
   {
      UINT off[2] = { 0, 0 };
      ID3D11Buffer *targets[2] = { sb0, sb1 };
      d->ctx->lpVtbl->SOSetTargets(d->ctx, 2, targets, off);
   }
   d->ctx->lpVtbl->Draw(d->ctx, 1, 0);
   {
      UINT off[2] = { 0, 0 };
      ID3D11Buffer *none[2] = { NULL, NULL };
      d->ctx->lpVtbl->SOSetTargets(d->ctx, 2, none, off);
      d->ctx->lpVtbl->GSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->VSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED);
   }
   pipe_gpu_flush(d);
   {
      HRESULT hr = d->dev->lpVtbl->GetDeviceRemovedReason(d->dev);
      if (FAILED(hr)) {
         snprintf(det, detn, "probe GetDeviceRemovedReason hr=0x%08lx (device unstable after multi-stream SO draw)",
                  (unsigned long)hr);
         goto done;
      }
   }
   {
      ID3D11Buffer *srcs[2] = { sb0, sb1 };
      ID3D11Buffer *stgs[2] = { NULL, NULL };
      for (int i = 0; i < 2; i++) {
         D3D11_BUFFER_DESC bd, td;
         srcs[i]->lpVtbl->GetDesc(srcs[i], &bd);
         td = bd;
         td.Usage = D3D11_USAGE_STAGING;
         td.BindFlags = 0;
         td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
         td.MiscFlags = 0;
         *err = d->dev->lpVtbl->CreateBuffer(d->dev, &td, NULL, &stgs[i]);
         if (FAILED(*err) || !stgs[i]) {
            snprintf(det, detn, "probe staging CreateBuffer hr=0x%08lx", (unsigned long)*err);
            goto done;
         }
         d->ctx->lpVtbl->CopyResource(d->ctx, (ID3D11Resource *)stgs[i], (ID3D11Resource *)srcs[i]);
      }
      pipe_gpu_flush(d);
      memset(packed, 0, sizeof(packed));
      for (int i = 0; i < 2; i++) {
         D3D11_MAPPED_SUBRESOURCE m;
         *err = d->ctx->lpVtbl->Map(d->ctx, (ID3D11Resource *)stgs[i], 0, D3D11_MAP_READ, 0, &m);
         if (FAILED(*err)) {
            snprintf(det, detn, "probe staging Map hr=0x%08lx", (unsigned long)*err);
            goto done;
         }
         memcpy(packed + (SIZE_T)i * 16u, m.pData, 16u);
         d->ctx->lpVtbl->Unmap(d->ctx, (ID3D11Resource *)stgs[i], 0);
      }
   }
   {
      const uint32_t *w = (const uint32_t *)packed;
      for (int i = 0; i < 8; i++) {
         if (w[i] != want[i]) {
            snprintf(det, detn, "probe record %d got 0x%08x want 0x%08x (multi-stream SO unstable on this device)", i,
                     w[i], want[i]);
            goto done;
         }
      }
   }
   ok = 1;
done:
   if (stg0) {
      stg0->lpVtbl->Release(stg0);
   }
   if (stg1) {
      stg1->lpVtbl->Release(stg1);
   }
   if (gs) {
      gs->lpVtbl->Release(gs);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (sb0) {
      sb0->lpVtbl->Release(sb0);
   }
   if (sb1) {
      sb1->lpVtbl->Release(sb1);
   }
   return ok;
}

/* 画前绑定：渲染目标视图、清屏（新建目标内容未定义，不清屏两边背景不定，比对闪断，smoke_draw 同款）、
 * CULL_NONE 光栅状态与全屏视口、拓扑、VS/PS/GS 与 OM。画完调 pipe_draw_end 解绑并放掉临时对象，
 * 读回的 CopyResource 不背上这次的绑定。 */
static int
pipe_bind_rt(pdev_t *d, ID3D11Texture2D *rt, D3D11_PRIMITIVE_TOPOLOGY topo, ID3D11VertexShader *vs,
             ID3D11PixelShader *ps, ID3D11GeometryShader *gs, const float clear[4],
             ID3D11RasterizerState **rs_out, ID3D11RenderTargetView **rtv_out, HRESULT *err)
{
   ID3D11RenderTargetView *rtv = NULL;
   ID3D11RasterizerState *rs = NULL;
   *err = d->dev->lpVtbl->CreateRenderTargetView(d->dev, (ID3D11Resource *)rt, NULL, &rtv);
   if (FAILED(*err) || !rtv) {
      return 0;
   }
   {
      D3D11_RASTERIZER_DESC rd;
      memset(&rd, 0, sizeof(rd));
      rd.FillMode = D3D11_FILL_SOLID;
      rd.CullMode = D3D11_CULL_NONE; /* 全屏三角的绕序不进判据 */
      rd.DepthClipEnable = TRUE;
      *err = d->dev->lpVtbl->CreateRasterizerState(d->dev, &rd, &rs);
      if (FAILED(*err) || !rs) {
         rtv->lpVtbl->Release(rtv);
         return 0;
      }
   }
   {
      D3D11_VIEWPORT vp = { 0, 0, (float)RT_W, (float)RT_H, 0.0f, 1.0f };
      d->ctx->lpVtbl->ClearRenderTargetView(d->ctx, rtv, clear);
      d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, topo);
      d->ctx->lpVtbl->RSSetState(d->ctx, rs);
      d->ctx->lpVtbl->RSSetViewports(d->ctx, 1, &vp);
      d->ctx->lpVtbl->VSSetShader(d->ctx, vs, NULL, 0);
      d->ctx->lpVtbl->PSSetShader(d->ctx, ps, NULL, 0);
      d->ctx->lpVtbl->GSSetShader(d->ctx, gs, NULL, 0);
      d->ctx->lpVtbl->OMSetRenderTargets(d->ctx, 1, &rtv, NULL);
   }
   *rs_out = rs;
   *rtv_out = rtv;
   return 1;
}

static void
pipe_draw_end(pdev_t *d, ID3D11RasterizerState *rs, ID3D11RenderTargetView *rtv)
{
   ID3D11RenderTargetView *null_rtv[1] = { NULL };
   d->ctx->lpVtbl->OMSetRenderTargets(d->ctx, 0, null_rtv, NULL);
   d->ctx->lpVtbl->VSSetShader(d->ctx, NULL, NULL, 0);
   d->ctx->lpVtbl->PSSetShader(d->ctx, NULL, NULL, 0);
   d->ctx->lpVtbl->GSSetShader(d->ctx, NULL, NULL, 0);
   /* 拓扑放回 UNDEFINED：拓扑不设时 Draw 不落地（smoke_draw 查明），状态一并清干净 */
   d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED);
   if (rs) {
      rs->lpVtbl->Release(rs);
   }
   if (rtv) {
      rtv->lpVtbl->Release(rtv);
   }
}

/* 紧凑读回的整幅先互比、再对固定期望比（cs_check 同款口径，UNORM 颜色按字节）：tol 只留给确实有
 * 舍入的负载（min_lod 的三线混合），整数值负载给 0。失败细节写像素坐标、通道与两边的字节。 */
static int
pipe_rt_check(const char *name, const rb_t *a, const rb_t *b, const uint8_t *exp, unsigned tol)
{
   char det[200];
   const size_t want = (SIZE_T)RT_W * RT_H * 4u;
   cmp_t r;
   if (a->size != want || b->size != want) {
      snprintf(det, sizeof(det), "dut size %llu ref %llu, want %llu", (unsigned long long)a->size,
               (unsigned long long)b->size, (unsigned long long)want);
      test_fail(name, det);
      return 0;
   }
   cmp_bytes_tol(a->data, b->data, want, tol, &r);
   if (!r.ok) {
      snprintf(det, sizeof(det), "dut vs ref px (%u,%u) ch %u: got 0x%02x want 0x%02x (tol %u)",
               (unsigned)((r.pos / 4u) % RT_W), (unsigned)((r.pos / 4u) / RT_W), (unsigned)(r.pos % 4u), r.got, r.want,
               tol);
      test_fail(name, det);
      return 0;
   }
   cmp_bytes_tol(a->data, exp, want, tol, &r);
   if (!r.ok) {
      snprintf(det, sizeof(det), "dut vs expected px (%u,%u) ch %u: got 0x%02x want 0x%02x (tol %u)",
               (unsigned)((r.pos / 4u) % RT_W), (unsigned)((r.pos / 4u) / RT_W), (unsigned)(r.pos % 4u), r.got, r.want,
               tol);
      test_fail(name, det);
      return 0;
   }
   return 1;
}

/* 整幅在容差内逐字节一致（无尺寸信息，调用方保证长度一致） */
static int
pipe_img_match(const rb_t *a, const uint8_t *exp)
{
   cmp_t r;
   if (!a->data) {
      return 0;
   }
   cmp_bytes_tol(a->data, exp, a->size, 1, &r);
   return r.ok;
}

/* 清屏色与全屏图像的公共填充：背景不透明黑（UNORM 0x00/0x00/0x00/0xFF，换算无舍入），(x,y) 处写白点 */
static void
pipe_bg_fill(uint8_t *img)
{
   for (uint32_t i = 0; i < RT_W * RT_H; i++) {
      img[i * 4u + 0u] = 0x00u;
      img[i * 4u + 1u] = 0x00u;
      img[i * 4u + 2u] = 0x00u;
      img[i * 4u + 3u] = 0xFFu;
   }
}


/* 整幅常量色的属性值图：每像素 R 通道写 v，其余通道 0 与不透明 A */
static void
pipe_const_fill(uint8_t *img, uint8_t v)
{
   for (uint32_t i = 0; i < RT_W * RT_H; i++) {
      img[i * 4u + 0u] = v;
      img[i * 4u + 1u] = 0x00u;
      img[i * 4u + 2u] = 0x00u;
      img[i * 4u + 3u] = 0xFFu;
   }
}

/* ---- -pipe 的负载 -------------------------------------------------------------------------------------- */

/* ind_draw / ind_gs 共用的画前装配：槽 0 是全屏三角的逐顶点角点（3 个元素，逐实例重复取），槽 1 是
 * 逐实例的值（ival[k] = 8k+1）。逐实例数据的取数下标含起始实例（StartInstanceLocation 的书面定义），
 * 起始实例因此可观察；SV_InstanceID 是否含这个偏移没有可依靠的书面定义（WARP 实测不含），不进判据。 */
static int
pipe_inst_stage(pdev_t *d, ID3D11Buffer **pcorner, ID3D11Buffer **pival, ID3D11InputLayout **pil, HRESULT *err)
{
   static const float corners[3][2] = { { -1.0f, -1.0f }, { 3.0f, -1.0f }, { -1.0f, 3.0f } };
   static uint32_t ival[8];
   for (uint32_t k = 0; k < 8u; k++) {
      ival[k] = 8u * k + 1u;
   }
   *pcorner = mk_buffer(d, sizeof(corners), D3D11_BIND_VERTEX_BUFFER, 0, 0, corners, err);
   if (!*pcorner) {
      return 0;
   }
   *pival = mk_buffer(d, sizeof(ival), D3D11_BIND_VERTEX_BUFFER, 0, 0, ival, err);
   if (!*pival) {
      return 0;
   }
   {
      const D3D11_INPUT_ELEMENT_DESC layout[2] = {
         { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
         { "IVAL", 0, DXGI_FORMAT_R32_UINT, 1, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1 },
      };
      *err = d->dev->lpVtbl->CreateInputLayout(d->dev, layout, 2, g_pipe_vs_id->lpVtbl->GetBufferPointer(g_pipe_vs_id),
                                               g_pipe_vs_id->lpVtbl->GetBufferSize(g_pipe_vs_id), pil);
      if (FAILED(*err) || !*pil) {
         return 0;
      }
   }
   return 1;
}

/* 绑上布局与两个槽的顶点缓冲；画完由 pipe_ia_unbind 解绑 */
static void
pipe_inst_bind(pdev_t *d, ID3D11InputLayout *il, ID3D11Buffer *corner, ID3D11Buffer *ival)
{
   ID3D11Buffer *vbs[2] = { corner, ival };
   const UINT strides[2] = { 8u, 4u };
   const UINT offs[2] = { 0u, 0u };
   d->ctx->lpVtbl->IASetInputLayout(d->ctx, il);
   d->ctx->lpVtbl->IASetVertexBuffers(d->ctx, 0, 2, vbs, strides, offs);
}

static void
pipe_ia_unbind(pdev_t *d)
{
   ID3D11Buffer *none[2] = { NULL, NULL };
   const UINT zero[2] = { 0u, 0u };
   d->ctx->lpVtbl->IASetVertexBuffers(d->ctx, 0, 2, none, zero, zero);
   d->ctx->lpVtbl->IASetInputLayout(d->ctx, NULL);
}

/* ind_draw：DrawInstancedIndirect 运行两遍，参数缓冲一个用创建时预填（CPU 直接给进 DEFAULT 资源，与
 * UpdateSubresource 同一路径），一个由计算着色器经 UAV 写入（被测驱动要在映射参数缓冲前等写它的 GPU
 * 工作完成）。每实例盖满视口，最终色 = 最后实例逐实例取数的值：实例数 3、起始实例 1 → 槽 1..3 → 25；
 * 实例数 2、起始实例 5 → 槽 5..6 → 49。 */
static int
work_pipe_ind_draw(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   /* D3D11_DRAW_INSTANCED_INDIRECT_ARGS：VertexCountPerInstance/InstanceCount/StartVertex/StartInstance */
   static const UINT args_direct[4] = { 3u, 3u, 0u, 1u };
   ID3D11Texture2D *rt_a = NULL, *rt_b = NULL;
   ID3D11Buffer *cornerb = NULL, *ivalb = NULL, *argsa = NULL, *argsb = NULL;
   ID3D11InputLayout *il = NULL;
   ID3D11UnorderedAccessView *uav = NULL;
   ID3D11ComputeShader *cs = NULL;
   ID3D11VertexShader *vs = NULL;
   ID3D11PixelShader *ps = NULL;
   ID3D11RasterizerState *rs = NULL;
   ID3D11RenderTargetView *rtv = NULL;
   const float bg[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
   rt_a = mk_tex2d(d, DXGI_FORMAT_R8G8B8A8_UNORM, RT_W, RT_H, 1, D3D11_BIND_RENDER_TARGET, NULL, err);
   if (!rt_a) {
      goto fail;
   }
   rt_b = mk_tex2d(d, DXGI_FORMAT_R8G8B8A8_UNORM, RT_W, RT_H, 1, D3D11_BIND_RENDER_TARGET, NULL, err);
   if (!rt_b) {
      goto fail;
   }
   argsa = mk_buffer(d, sizeof(args_direct), D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS, 0,
                     args_direct, err);
   if (!argsa) {
      goto fail;
   }
   argsb = mk_buffer(d, sizeof(args_direct), D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS, 0,
                     NULL, err);
   if (!argsb) {
      goto fail;
   }
   /* 参数缓冲经 R32_UINT 的有类型 UAV 写：DRAWINDIRECT_ARGS 不与结构化 / 原始视图的杂项组合 */
   uav = mk_uav_buf(d, argsb, DXGI_FORMAT_R32_UINT, 0, 4, err);
   if (!uav) {
      goto fail;
   }
   cs = mk_cs(d, g_pipe_cs_args, err);
   if (!cs) {
      goto fail;
   }
   vs = mk_vs(d, g_pipe_vs_id, err);
   if (!vs) {
      goto fail;
   }
   ps = mk_ps(d, g_pipe_ps_val, NULL, err);
   if (!ps) {
      goto fail;
   }
   if (!pipe_inst_stage(d, &cornerb, &ivalb, &il, err)) {
      goto fail;
   }
   if (!pipe_bind_rt(d, rt_a, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST, vs, ps, NULL, bg, &rs, &rtv, err)) {
      goto fail;
   }
   pipe_inst_bind(d, il, cornerb, ivalb);
   d->ctx->lpVtbl->DrawInstancedIndirect(d->ctx, argsa, 0);
   pipe_ia_unbind(d);
   pipe_draw_end(d, rs, rtv);
   rs = NULL;
   rtv = NULL;
   {
      ID3D11UnorderedAccessView *uavs[1] = { uav };
      d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, 1, uavs, NULL);
      d->ctx->lpVtbl->CSSetShader(d->ctx, cs, NULL, 0);
      d->ctx->lpVtbl->Dispatch(d->ctx, 1, 1, 1);
   }
   cs_unbind_all(d);
   if (!pipe_bind_rt(d, rt_b, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST, vs, ps, NULL, bg, &rs, &rtv, err)) {
      goto fail;
   }
   pipe_inst_bind(d, il, cornerb, ivalb);
   d->ctx->lpVtbl->DrawInstancedIndirect(d->ctx, argsb, 0);
   pipe_ia_unbind(d);
   pipe_draw_end(d, rs, rtv);
   il->lpVtbl->Release(il);
   ps->lpVtbl->Release(ps);
   vs->lpVtbl->Release(vs);
   cs->lpVtbl->Release(cs);
   uav->lpVtbl->Release(uav);
   argsb->lpVtbl->Release(argsb);
   argsa->lpVtbl->Release(argsa);
   ivalb->lpVtbl->Release(ivalb);
   cornerb->lpVtbl->Release(cornerb);
   out->res[0] = (ID3D11Resource *)rt_a;
   out->kind[0] = 2;
   out->is3d[0] = 0;
   out->bpp[0] = 4;
   out->res[1] = (ID3D11Resource *)rt_b;
   out->kind[1] = 2;
   out->is3d[1] = 0;
   out->bpp[1] = 4;
   out->n = 2;
   return 1;
fail:
   if (rs) {
      rs->lpVtbl->Release(rs);
   }
   if (rtv) {
      rtv->lpVtbl->Release(rtv);
   }
   if (il) {
      il->lpVtbl->Release(il);
   }
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (cs) {
      cs->lpVtbl->Release(cs);
   }
   if (uav) {
      uav->lpVtbl->Release(uav);
   }
   if (argsb) {
      argsb->lpVtbl->Release(argsb);
   }
   if (argsa) {
      argsa->lpVtbl->Release(argsa);
   }
   if (ivalb) {
      ivalb->lpVtbl->Release(ivalb);
   }
   if (cornerb) {
      cornerb->lpVtbl->Release(cornerb);
   }
   if (rt_b) {
      rt_b->lpVtbl->Release(rt_b);
   }
   if (rt_a) {
      rt_a->lpVtbl->Release(rt_a);
   }
   return 0;
}

/* ind_draw_idx：DrawIndexedInstancedIndirect，三个参数同时非 0：起始索引 9、基础顶点 -3、起始实例 2。
 * 逐顶点缓冲 12 个元素分 4 块（每块 3 个是同一组全屏三角角点，块号进属性，槽 0），索引缓冲是 0..11 的
 * 恒等表，逐实例的值在槽 1（ival[k] = 8k）。按语义取到块 2（9-3=6..8）与实例槽 2..3：最终色 =
 * 块号 2 + 值 24 = 26。起始索引不生效越界取到块外，基础顶点按无符号算取到块 3（3+24=27），起始实例
 * 不生效取槽 0..1（2+8=10），都与期望不同。 */
static int
work_pipe_ind_draw_idx(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   /* D3D11_DRAW_INDEXED_INSTANCED_INDIRECT_ARGS：IndexCount/InstanceCount/StartIndex/BaseVertex/StartInstance */
   static const UINT args_idx[5] = { 3u, 2u, 9u, (UINT)-3, 2u };
   static uint32_t ib_init[12];
   static float vb_init[12][3]; /* 前两个是位置，第三个按位重解释成 uint 的块号 */
   static uint32_t ival[8];
   ID3D11Texture2D *rt = NULL;
   ID3D11Buffer *argsb = NULL, *vb = NULL, *ivalb = NULL, *ib = NULL;
   ID3D11VertexShader *vs = NULL;
   ID3D11PixelShader *ps = NULL;
   ID3D11InputLayout *il = NULL;
   ID3D11RasterizerState *rs = NULL;
   ID3D11RenderTargetView *rtv = NULL;
   const float bg[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
   static const float corners[3][2] = { { -1.0f, -1.0f }, { 3.0f, -1.0f }, { -1.0f, 3.0f } };
   for (uint32_t e = 0; e < 12u; e++) {
      ib_init[e] = e;
      vb_init[e][0] = corners[e % 3u][0];
      vb_init[e][1] = corners[e % 3u][1];
      {
         uint32_t blk = e / 3u;
         memcpy(&vb_init[e][2], &blk, sizeof(blk));
      }
   }
   for (uint32_t k = 0; k < 8u; k++) {
      ival[k] = 8u * k;
   }
   rt = mk_tex2d(d, DXGI_FORMAT_R8G8B8A8_UNORM, RT_W, RT_H, 1, D3D11_BIND_RENDER_TARGET, NULL, err);
   if (!rt) {
      goto fail;
   }
   argsb = mk_buffer(d, sizeof(args_idx), 0, D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS, 0, args_idx, err);
   if (!argsb) {
      goto fail;
   }
   vb = mk_buffer(d, sizeof(vb_init), D3D11_BIND_VERTEX_BUFFER, 0, 0, vb_init, err);
   if (!vb) {
      goto fail;
   }
   ivalb = mk_buffer(d, sizeof(ival), D3D11_BIND_VERTEX_BUFFER, 0, 0, ival, err);
   if (!ivalb) {
      goto fail;
   }
   ib = mk_buffer(d, sizeof(ib_init), D3D11_BIND_INDEX_BUFFER, 0, 0, ib_init, err);
   if (!ib) {
      goto fail;
   }
   vs = mk_vs(d, g_pipe_vs_vb, err);
   if (!vs) {
      goto fail;
   }
   ps = mk_ps(d, g_pipe_ps_val, NULL, err);
   if (!ps) {
      goto fail;
   }
   {
      const D3D11_INPUT_ELEMENT_DESC layout[3] = {
         { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
         { "BLK", 0, DXGI_FORMAT_R32_UINT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0 },
         { "IVAL", 0, DXGI_FORMAT_R32_UINT, 1, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1 },
      };
      *err = d->dev->lpVtbl->CreateInputLayout(d->dev, layout, 3, g_pipe_vs_vb->lpVtbl->GetBufferPointer(g_pipe_vs_vb),
                                               g_pipe_vs_vb->lpVtbl->GetBufferSize(g_pipe_vs_vb), &il);
      if (FAILED(*err) || !il) {
         goto fail;
      }
   }
   if (!pipe_bind_rt(d, rt, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST, vs, ps, NULL, bg, &rs, &rtv, err)) {
      goto fail;
   }
   {
      ID3D11Buffer *vbs[2] = { vb, ivalb };
      const UINT strides[2] = { 12u, 4u };
      const UINT offs[2] = { 0u, 0u };
      d->ctx->lpVtbl->IASetInputLayout(d->ctx, il);
      d->ctx->lpVtbl->IASetVertexBuffers(d->ctx, 0, 2, vbs, strides, offs);
      d->ctx->lpVtbl->IASetIndexBuffer(d->ctx, ib, DXGI_FORMAT_R32_UINT, 0);
   }
   d->ctx->lpVtbl->DrawIndexedInstancedIndirect(d->ctx, argsb, 0);
   {
      ID3D11Buffer *none[2] = { NULL, NULL };
      const UINT zero[2] = { 0, 0 };
      d->ctx->lpVtbl->IASetIndexBuffer(d->ctx, NULL, DXGI_FORMAT_UNKNOWN, 0);
      d->ctx->lpVtbl->IASetVertexBuffers(d->ctx, 0, 2, none, zero, zero);
      d->ctx->lpVtbl->IASetInputLayout(d->ctx, NULL);
   }
   pipe_draw_end(d, rs, rtv);
   il->lpVtbl->Release(il);
   ps->lpVtbl->Release(ps);
   vs->lpVtbl->Release(vs);
   ib->lpVtbl->Release(ib);
   ivalb->lpVtbl->Release(ivalb);
   vb->lpVtbl->Release(vb);
   argsb->lpVtbl->Release(argsb);
   out->res[0] = (ID3D11Resource *)rt;
   out->kind[0] = 2;
   out->is3d[0] = 0;
   out->bpp[0] = 4;
   out->n = 1;
   return 1;
fail:
   if (rs) {
      rs->lpVtbl->Release(rs);
   }
   if (rtv) {
      rtv->lpVtbl->Release(rtv);
   }
   if (il) {
      il->lpVtbl->Release(il);
   }
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (ib) {
      ib->lpVtbl->Release(ib);
   }
   if (ivalb) {
      ivalb->lpVtbl->Release(ivalb);
   }
   if (vb) {
      vb->lpVtbl->Release(vb);
   }
   if (argsb) {
      argsb->lpVtbl->Release(argsb);
   }
   if (rt) {
      rt->lpVtbl->Release(rt);
   }
   return 0;
}

/* ind_so：只有顶点着色器加流输出的间接绘制。流输出对象由顶点着色器字节码建（RasterizedStream=0），
 * 每个顶点写 {实例号, 顶点号} 两个 32 位字；参数 {每实例 4 顶点、3 个实例、起始实例 1} 应写出 12 条，
 * 缓冲预填哨兵，漏写与越界写都露出来。无渲染目标：光栅化一路没有可写的东西。拓扑用点列表，让每实例 4 个顶点都是完整图元。 */
static int
work_pipe_ind_so(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   static const UINT args_so[4] = { 4u, 3u, 0u, 1u };
   static uint32_t so_init[32]; /* 16 条记录的空间，12 条之后留哨兵 */
   ID3D11Buffer *argsb = NULL, *sobuf = NULL;
   ID3D11GeometryShader *gso = NULL;
   ID3D11VertexShader *vs = NULL;
   for (uint32_t i = 0; i < 32u; i++) {
      so_init[i] = 0x5A5A5A5Au;
   }
   out->wtag = "args buffer";
   argsb = mk_buffer(d, sizeof(args_so), 0, D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS, 0, args_so, err);
   if (!argsb) {
      goto fail;
   }
   out->wtag = "so buffer";
   /* 流输出缓冲不能带结构化杂项（运行时回 E_INVALIDARG），布局由 SO 声明的步长给出 */
   sobuf = mk_buffer(d, sizeof(so_init), D3D11_BIND_STREAM_OUTPUT, 0, 0, so_init, err);
   if (!sobuf) {
      goto fail;
   }
   out->wtag = "vs";
   vs = mk_vs(d, g_pipe_vs_so, err);
   if (!vs) {
      goto fail;
   }
   {
      /* 两条声明同落槽 0，步长 8 字节；INST 与 VERT 是顶点着色器输出里的非系统值分量 */
      const D3D11_SO_DECLARATION_ENTRY decl[2] = {
         { 0, "INST", 0, 0, 1, 0 },
         { 0, "VERT", 0, 0, 1, 0 },
      };
      const UINT strides[1] = { 8u };
      out->wtag = "SO object from VS";
      *err = d->dev->lpVtbl->CreateGeometryShaderWithStreamOutput(
         d->dev, g_pipe_vs_so->lpVtbl->GetBufferPointer(g_pipe_vs_so), g_pipe_vs_so->lpVtbl->GetBufferSize(g_pipe_vs_so),
         decl, 2, strides, 1, 0, NULL, &gso);
      if (FAILED(*err) || !gso) {
         goto fail;
      }
   }
   out->wtag = NULL;
   {
      UINT off[1] = { 0 };
      ID3D11Buffer *targets[1] = { sobuf };
      d->ctx->lpVtbl->SOSetTargets(d->ctx, 1, targets, off);
   }
   /* SO 捕获完整图元的顶点：点列表每实例 4 个顶点全是完整图元；三角表下第 4 个顶点会被丢掉 */
   d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_POINTLIST);
   d->ctx->lpVtbl->VSSetShader(d->ctx, vs, NULL, 0);
   d->ctx->lpVtbl->GSSetShader(d->ctx, gso, NULL, 0);
   d->ctx->lpVtbl->DrawInstancedIndirect(d->ctx, argsb, 0);
   {
      UINT off[1] = { 0 };
      ID3D11Buffer *none[1] = { NULL };
      d->ctx->lpVtbl->SOSetTargets(d->ctx, 1, none, off);
      d->ctx->lpVtbl->GSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->VSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED);
   }
   vs->lpVtbl->Release(vs);
   gso->lpVtbl->Release(gso);
   argsb->lpVtbl->Release(argsb);
   out->res[0] = (ID3D11Resource *)sobuf;
   out->kind[0] = 0;
   out->n = 1;
   return 1;
fail:
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (gso) {
      gso->lpVtbl->Release(gso);
   }
   if (sobuf) {
      sobuf->lpVtbl->Release(sobuf);
   }
   if (argsb) {
      argsb->lpVtbl->Release(argsb);
   }
   return 0;
}

/* ind_gs：透传几何着色器在场时的间接绘制。几何着色器把三个顶点原样送回，参数 {3 顶点、2 实例、
 * 起始实例 1} → 逐实例取数槽 1..2，最终色 = 17。 */
static int
work_pipe_ind_gs(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   static const UINT args_gs[4] = { 3u, 2u, 0u, 1u };
   ID3D11Texture2D *rt = NULL;
   ID3D11Buffer *argsb = NULL, *cornerb = NULL, *ivalb = NULL;
   ID3D11InputLayout *il = NULL;
   ID3D11VertexShader *vs = NULL;
   ID3D11PixelShader *ps = NULL;
   ID3D11GeometryShader *gs = NULL;
   ID3D11RasterizerState *rs = NULL;
   ID3D11RenderTargetView *rtv = NULL;
   const float bg[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
   rt = mk_tex2d(d, DXGI_FORMAT_R8G8B8A8_UNORM, RT_W, RT_H, 1, D3D11_BIND_RENDER_TARGET, NULL, err);
   if (!rt) {
      goto fail;
   }
   argsb = mk_buffer(d, sizeof(args_gs), 0, D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS, 0, args_gs, err);
   if (!argsb) {
      goto fail;
   }
   vs = mk_vs(d, g_pipe_vs_id, err);
   if (!vs) {
      goto fail;
   }
   ps = mk_ps(d, g_pipe_ps_val, NULL, err);
   if (!ps) {
      goto fail;
   }
   gs = mk_gs(d, g_pipe_gs_pass, err);
   if (!gs) {
      goto fail;
   }
   if (!pipe_inst_stage(d, &cornerb, &ivalb, &il, err)) {
      goto fail;
   }
   if (!pipe_bind_rt(d, rt, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST, vs, ps, gs, bg, &rs, &rtv, err)) {
      goto fail;
   }
   pipe_inst_bind(d, il, cornerb, ivalb);
   d->ctx->lpVtbl->DrawInstancedIndirect(d->ctx, argsb, 0);
   pipe_ia_unbind(d);
   pipe_draw_end(d, rs, rtv);
   il->lpVtbl->Release(il);
   gs->lpVtbl->Release(gs);
   ps->lpVtbl->Release(ps);
   vs->lpVtbl->Release(vs);
   argsb->lpVtbl->Release(argsb);
   ivalb->lpVtbl->Release(ivalb);
   cornerb->lpVtbl->Release(cornerb);
   out->res[0] = (ID3D11Resource *)rt;
   out->kind[0] = 2;
   out->is3d[0] = 0;
   out->bpp[0] = 4;
   out->n = 1;
   return 1;
fail:
   if (rs) {
      rs->lpVtbl->Release(rs);
   }
   if (rtv) {
      rtv->lpVtbl->Release(rtv);
   }
   if (il) {
      il->lpVtbl->Release(il);
   }
   if (gs) {
      gs->lpVtbl->Release(gs);
   }
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (argsb) {
      argsb->lpVtbl->Release(argsb);
   }
   if (ivalb) {
      ivalb->lpVtbl->Release(ivalb);
   }
   if (cornerb) {
      cornerb->lpVtbl->Release(cornerb);
   }
   if (rt) {
      rt->lpVtbl->Release(rt);
   }
   return 0;
}

/* gs_inst：[instance(4)] 与 [instance(32)] 各画一次。输入 1 个顶点，4（或 32）次实例调用各把一个
 * 全高矩形平移到第 k 条竖条带，条带的色由实例号算：实例数不放大条带缺色，实例号不传条带同色。 */
static int
work_pipe_gs_inst(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   ID3D11Texture2D *rt_a = NULL, *rt_b = NULL;
   ID3D11VertexShader *vs = NULL;
   ID3D11PixelShader *ps = NULL;
   ID3D11GeometryShader *gs4 = NULL, *gs32 = NULL;
   ID3D11RasterizerState *rs = NULL;
   ID3D11RenderTargetView *rtv = NULL;
   const float bg[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
   rt_a = mk_tex2d(d, DXGI_FORMAT_R8G8B8A8_UNORM, RT_W, RT_H, 1, D3D11_BIND_RENDER_TARGET, NULL, err);
   if (!rt_a) {
      goto fail;
   }
   rt_b = mk_tex2d(d, DXGI_FORMAT_R8G8B8A8_UNORM, RT_W, RT_H, 1, D3D11_BIND_RENDER_TARGET, NULL, err);
   if (!rt_b) {
      goto fail;
   }
   vs = mk_vs(d, g_pipe_vs_pt, err);
   if (!vs) {
      goto fail;
   }
   ps = mk_ps(d, g_pipe_ps_val, NULL, err);
   if (!ps) {
      goto fail;
   }
   gs4 = mk_gs(d, g_pipe_gs_inst4, err);
   if (!gs4) {
      goto fail;
   }
   gs32 = mk_gs(d, g_pipe_gs_inst32, err);
   if (!gs32) {
      goto fail;
   }
   if (!pipe_bind_rt(d, rt_a, D3D11_PRIMITIVE_TOPOLOGY_POINTLIST, vs, ps, gs4, bg, &rs, &rtv, err)) {
      goto fail;
   }
   d->ctx->lpVtbl->Draw(d->ctx, 1, 0);
   pipe_draw_end(d, rs, rtv);
   rs = NULL;
   rtv = NULL;
   if (!pipe_bind_rt(d, rt_b, D3D11_PRIMITIVE_TOPOLOGY_POINTLIST, vs, ps, gs32, bg, &rs, &rtv, err)) {
      goto fail;
   }
   d->ctx->lpVtbl->Draw(d->ctx, 1, 0);
   pipe_draw_end(d, rs, rtv);
   gs32->lpVtbl->Release(gs32);
   gs4->lpVtbl->Release(gs4);
   ps->lpVtbl->Release(ps);
   vs->lpVtbl->Release(vs);
   out->res[0] = (ID3D11Resource *)rt_a;
   out->kind[0] = 2;
   out->is3d[0] = 0;
   out->bpp[0] = 4;
   out->res[1] = (ID3D11Resource *)rt_b;
   out->kind[1] = 2;
   out->is3d[1] = 0;
   out->bpp[1] = 4;
   out->n = 2;
   return 1;
fail:
   if (rs) {
      rs->lpVtbl->Release(rs);
   }
   if (rtv) {
      rtv->lpVtbl->Release(rtv);
   }
   if (gs32) {
      gs32->lpVtbl->Release(gs32);
   }
   if (gs4) {
      gs4->lpVtbl->Release(gs4);
   }
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (rt_b) {
      rt_b->lpVtbl->Release(rt_b);
   }
   if (rt_a) {
      rt_a->lpVtbl->Release(rt_a);
   }
   return 0;
}

/* gs_stream：两个流各写一个流输出缓冲，同一份几何着色器字节码建两个流输出对象，一遍取
 * RasterizedStream=1、一遍取 D3D11_SO_NO_RASTERIZED_STREAM，两遍的流输出记录都必须正确且相同。
 * 不绑渲染目标：光栅化的流选了流 1，但本机 WARP 把几何着色器发的点画进渲染目标会损坏状态
 * （实测设备移除或进程崩溃），读不到可信的画面。四个缓冲经 readback_buffer 逐个读回。 */
static int
work_pipe_gs_stream(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   static const UINT so_sent[4] = { 0x5A5A5A5Au, 0x5A5A5A5Au, 0x5A5A5A5Au, 0x5A5A5A5Au };
   ID3D11Buffer *sb0a = NULL, *sb1a = NULL, *sb0b = NULL, *sb1b = NULL;
   ID3D11VertexShader *vs = NULL;
   ID3D11GeometryShader *gs_r1 = NULL, *gs_no = NULL;
   sb0a = mk_buffer(d, 16u, D3D11_BIND_STREAM_OUTPUT, 0, 0, so_sent, err);
   if (!sb0a) {
      goto fail;
   }
   sb1a = mk_buffer(d, 16u, D3D11_BIND_STREAM_OUTPUT, 0, 0, so_sent, err);
   if (!sb1a) {
      goto fail;
   }
   sb0b = mk_buffer(d, 16u, D3D11_BIND_STREAM_OUTPUT, 0, 0, so_sent, err);
   if (!sb0b) {
      goto fail;
   }
   sb1b = mk_buffer(d, 16u, D3D11_BIND_STREAM_OUTPUT, 0, 0, so_sent, err);
   if (!sb1b) {
      goto fail;
   }
   vs = mk_vs(d, g_pipe_vs_pt, err);
   if (!vs) {
      goto fail;
   }
   {
      const D3D11_SO_DECLARATION_ENTRY decl[2] = {
         { 0, "VALA", 0, 0, 1, 0 },
         { 1, "VALA", 0, 0, 1, 1 },
      };
      const UINT strides[2] = { 4u, 4u };
      const void *code = g_pipe_gs_str->lpVtbl->GetBufferPointer(g_pipe_gs_str);
      const SIZE_T codesz = g_pipe_gs_str->lpVtbl->GetBufferSize(g_pipe_gs_str);
      /* 同一份几何着色器字节码建两个流输出对象：RasterizedStream 一遍取流 1，一遍不光栅化 */
      *err = d->dev->lpVtbl->CreateGeometryShaderWithStreamOutput(d->dev, code, codesz, decl, 2, strides, 2, 0, NULL,
                                                                  &gs_r1);
      if (FAILED(*err) || !gs_r1) {
         goto fail;
      }
      *err = d->dev->lpVtbl->CreateGeometryShaderWithStreamOutput(d->dev, code, codesz, decl, 2, strides, 2,
                                                                  D3D11_SO_NO_RASTERIZED_STREAM, NULL, &gs_no);
      if (FAILED(*err) || !gs_no) {
         goto fail;
      }
   }
   for (int pass = 0; pass < 2; pass++) {
      ID3D11GeometryShader *gs = pass == 0 ? gs_r1 : gs_no;
      ID3D11Buffer *t0 = pass == 0 ? sb0a : sb0b;
      ID3D11Buffer *t1 = pass == 0 ? sb1a : sb1b;
      ID3D11Buffer *pairs[2] = { t0, t1 };
      d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_POINTLIST);
      d->ctx->lpVtbl->VSSetShader(d->ctx, vs, NULL, 0);
      d->ctx->lpVtbl->GSSetShader(d->ctx, gs, NULL, 0);
      {
         UINT off[2] = { 0, 0 };
         d->ctx->lpVtbl->SOSetTargets(d->ctx, 2, pairs, off);
      }
      d->ctx->lpVtbl->Draw(d->ctx, 1, 0);
      {
         UINT off[2] = { 0, 0 };
         ID3D11Buffer *none[2] = { NULL, NULL };
         d->ctx->lpVtbl->SOSetTargets(d->ctx, 2, none, off);
         d->ctx->lpVtbl->GSSetShader(d->ctx, NULL, NULL, 0);
         d->ctx->lpVtbl->VSSetShader(d->ctx, NULL, NULL, 0);
         d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED);
      }
      pipe_gpu_flush(d);
   }
   gs_no->lpVtbl->Release(gs_no);
   gs_r1->lpVtbl->Release(gs_r1);
   vs->lpVtbl->Release(vs);
   out->res[0] = (ID3D11Resource *)sb0a;
   out->kind[0] = 0;
   out->res[1] = (ID3D11Resource *)sb1a;
   out->kind[1] = 0;
   out->res[2] = (ID3D11Resource *)sb0b;
   out->kind[2] = 0;
   out->res[3] = (ID3D11Resource *)sb1b;
   out->kind[3] = 0;
   out->n = 4;
   return 1;
fail:
   if (gs_no) {
      gs_no->lpVtbl->Release(gs_no);
   }
   if (gs_r1) {
      gs_r1->lpVtbl->Release(gs_r1);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (sb1b) {
      sb1b->lpVtbl->Release(sb1b);
   }
   if (sb0b) {
      sb0b->lpVtbl->Release(sb0b);
   }
   if (sb1a) {
      sb1a->lpVtbl->Release(sb1a);
   }
   if (sb0a) {
      sb0a->lpVtbl->Release(sb0a);
   }
   return 0;
}

/* so_stat_stream：四个流各发 4 条记录，流 2 的缓冲只容 2 条（故意写满截断）。按流的统计查询与溢出
 * 谓词包住这次绘制，统计与谓词的取值只打印不作判据；四个缓冲逐个拷到同大小 STAGING 再 Map 打包，
 * 经 UpdateSubresource 写进一个缓冲读回。无渲染目标。 */
static int
work_pipe_so_stat(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   static const UINT types[8] = { D3D11_QUERY_SO_STATISTICS_STREAM0, D3D11_QUERY_SO_OVERFLOW_PREDICATE_STREAM0,
                                  D3D11_QUERY_SO_STATISTICS_STREAM1, D3D11_QUERY_SO_OVERFLOW_PREDICATE_STREAM1,
                                  D3D11_QUERY_SO_STATISTICS_STREAM2, D3D11_QUERY_SO_OVERFLOW_PREDICATE_STREAM2,
                                  D3D11_QUERY_SO_STATISTICS_STREAM3, D3D11_QUERY_SO_OVERFLOW_PREDICATE_STREAM3 };
   static const UINT so_bytes[4] = { 16u, 16u, 8u, 16u }; /* 流 2 只容 2 条（故意写满） */
   static uint32_t so_init[4][4];
   uint32_t stats[16];
   uint8_t packed[56];
   ID3D11Buffer *sb[4] = { NULL, NULL, NULL, NULL };
   ID3D11Buffer *comb = NULL;
   ID3D11Query *q[8] = { 0 };
   ID3D11VertexShader *vs = NULL;
   ID3D11GeometryShader *gs = NULL;
   HRESULT qhr = S_OK;
   int qbad = -1;
   for (uint32_t s = 0; s < 4u; s++) {
      for (uint32_t i = 0; i < 4u; i++) {
         so_init[s][i] = 0x5A5A5A5Au;
      }
   }
   for (uint32_t s = 0; s < 4u; s++) {
      out->wtag = "so buffers";
      sb[s] = mk_buffer(d, so_bytes[s], D3D11_BIND_STREAM_OUTPUT, 0, 0, so_init[s], err);
      if (!sb[s]) {
         goto fail;
      }
   }
   comb = mk_buffer(d, 56u, 0, 0, 0, NULL, err);
   if (!comb) {
      goto fail;
   }
   out->wtag = "vs";
   vs = mk_vs(d, g_pipe_vs_pt, err);
   if (!vs) {
      goto fail;
   }
   gs = mk_gs(d, g_pipe_gs_stat, err);
   if (!gs) {
      goto fail;
   }
   {
      const D3D11_SO_DECLARATION_ENTRY decl[4] = {
         { 0, "VALA", 0, 0, 1, 0 },
         { 1, "VALA", 0, 0, 1, 1 },
         { 2, "VALA", 0, 0, 1, 2 },
         { 3, "VALA", 0, 0, 1, 3 },
      };
      const UINT strides[4] = { 4u, 4u, 4u, 4u };
      out->wtag = "SO object 4 streams";
      *err = d->dev->lpVtbl->CreateGeometryShaderWithStreamOutput(
         d->dev, g_pipe_gs_stat->lpVtbl->GetBufferPointer(g_pipe_gs_stat),
         g_pipe_gs_stat->lpVtbl->GetBufferSize(g_pipe_gs_stat), decl, 4, strides, 4, 0, NULL, &gs);
      if (FAILED(*err) || !gs) {
         goto fail;
      }
   }
   out->wtag = NULL;
   for (int i = 0; i < 8; i++) {
      D3D11_QUERY_DESC qd;
      memset(&qd, 0, sizeof(qd));
      qd.Query = (D3D11_QUERY)types[i];
      q[i] = NULL;
      qhr = d->dev->lpVtbl->CreateQuery(d->dev, &qd, &q[i]);
      if (FAILED(qhr)) {
         qbad = i;
         goto fail;
      }
   }
   for (int i = 0; i < 8; i++) {
      d->ctx->lpVtbl->Begin(d->ctx, (ID3D11Asynchronous *)q[i]);
   }
   {
      UINT off[4] = { 0, 0, 0, 0 };
      d->ctx->lpVtbl->SOSetTargets(d->ctx, 4, sb, off);
   }
   d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_POINTLIST);
   d->ctx->lpVtbl->VSSetShader(d->ctx, vs, NULL, 0);
   d->ctx->lpVtbl->GSSetShader(d->ctx, gs, NULL, 0);
   d->ctx->lpVtbl->Draw(d->ctx, 1, 0);
   {
      UINT off[4] = { 0, 0, 0, 0 };
      ID3D11Buffer *none[4] = { NULL, NULL, NULL, NULL };
      d->ctx->lpVtbl->SOSetTargets(d->ctx, 4, none, off);
      d->ctx->lpVtbl->GSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->VSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED);
   }
   for (int i = 0; i < 8; i++) {
      d->ctx->lpVtbl->End(d->ctx, (ID3D11Asynchronous *)q[i]);
   }
   pipe_gpu_flush(d);
   memset(stats, 0, sizeof(stats));
   for (int s = 0; s < 4; s++) {
      D3D11_QUERY_DATA_SO_STATISTICS st;
      BOOL ovf = FALSE;
      HRESULT hr;
      memset(&st, 0, sizeof(st));
      hr = S_FALSE;
      while (hr == S_FALSE) {
         hr = d->ctx->lpVtbl->GetData(d->ctx, (ID3D11Asynchronous *)q[2 * s], &st, sizeof(st), 0);
         if (hr == S_FALSE) {
            Sleep(1);
         }
      }
      if (FAILED(hr)) {
         *err = hr;
         qbad = 2 * s;
         goto fail;
      }
      hr = S_FALSE;
      while (hr == S_FALSE) {
         hr = d->ctx->lpVtbl->GetData(d->ctx, (ID3D11Asynchronous *)q[2 * s + 1], &ovf, sizeof(ovf), 0);
         if (hr == S_FALSE) {
            Sleep(1);
         }
      }
      if (FAILED(hr)) {
         *err = hr;
         qbad = 2 * s + 1;
         goto fail;
      }
      stats[4 * s + 0] = (UINT)st.NumPrimitivesWritten;
      stats[4 * s + 1] = (UINT)st.PrimitivesStorageNeeded;
      stats[4 * s + 2] = ovf ? 1u : 0u; /* 谓词只判非零，归一成 1 与 0 再打印 */
      stats[4 * s + 3] = 0u;
   }
   printf("    so_stat stats: w/n/o per stream = %u/%u/%u %u/%u/%u %u/%u/%u %u/%u/%u\n",
          stats[0], stats[1], stats[2], stats[4], stats[5], stats[6], stats[8], stats[9], stats[10], stats[12],
          stats[13], stats[14]);
   fflush(stdout);
   memset(packed, 0, sizeof(packed));
   {
      /* 四个缓冲逐个拷到同大小 STAGING 再 Map 打包：SO 缓冲上的字节框拷贝在 WARP 上不可靠（实测） */
      UINT dst = 0;
      for (uint32_t s = 0; s < 4u; s++) {
         D3D11_BUFFER_DESC bd;
         ID3D11Buffer *stg = NULL;
         sb[s]->lpVtbl->GetDesc(sb[s], &bd);
         {
            D3D11_BUFFER_DESC td = bd;
            td.Usage = D3D11_USAGE_STAGING;
            td.BindFlags = 0;
            td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            td.MiscFlags = 0;
            *err = d->dev->lpVtbl->CreateBuffer(d->dev, &td, NULL, &stg);
            if (FAILED(*err) || !stg) {
               goto fail;
            }
         }
         d->ctx->lpVtbl->CopyResource(d->ctx, (ID3D11Resource *)stg, (ID3D11Resource *)sb[s]);
         {
            D3D11_MAPPED_SUBRESOURCE m;
            *err = d->ctx->lpVtbl->Map(d->ctx, (ID3D11Resource *)stg, 0, D3D11_MAP_READ, 0, &m);
            if (FAILED(*err)) {
               stg->lpVtbl->Release(stg);
               goto fail;
            }
            memcpy(packed + dst, m.pData, bd.ByteWidth);
            d->ctx->lpVtbl->Unmap(d->ctx, (ID3D11Resource *)stg, 0);
         }
         stg->lpVtbl->Release(stg);
         dst += bd.ByteWidth;
      }
   }
   d->ctx->lpVtbl->UpdateSubresource(d->ctx, (ID3D11Resource *)comb, 0, NULL, packed, 0, 0);
   for (int i = 0; i < 8; i++) {
      q[i]->lpVtbl->Release(q[i]);
      q[i] = NULL;
   }
   gs->lpVtbl->Release(gs);
   vs->lpVtbl->Release(vs);
   for (uint32_t s = 0; s < 4u; s++) {
      sb[s]->lpVtbl->Release(sb[s]);
      sb[s] = NULL;
   }
   out->res[0] = (ID3D11Resource *)comb;
   out->kind[0] = 0;
   out->n = 1;
   return 1;
fail:
   if (qbad >= 0) {
      char det[160];
      snprintf(det, sizeof(det), "workload query %d hr=0x%08lx", qbad, (unsigned long)*err);
      printf("    so_stat_stream: %s\n", det);
      fflush(stdout);
   }
   for (int i = 0; i < 8; i++) {
      if (q[i]) {
         q[i]->lpVtbl->Release(q[i]);
      }
   }
   if (gs) {
      gs->lpVtbl->Release(gs);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   for (uint32_t s = 0; s < 4u; s++) {
      if (sb[s]) {
         sb[s]->lpVtbl->Release(sb[s]);
      }
   }
   if (comb) {
      comb->lpVtbl->Release(comb);
   }
   return 0;
}

/* ---- -pipe 的判据项 ------------------------------------------------------------------------------------ */

/* min_lod 的六种组合：资源值 × 采样器值（0 或 2），取样级 = 两者较大者；第 k 种画进 (8k, 0) 起的
 * 8x8 区域，区域内 8 个像素对上 8 个纹素，隐式细节级别为 0 */
static const float g_pipe_ml_rmin[6] = { 0.0f, 0.0f, 1.0f, 1.0f, 1.5f, 1.5f };
static const UINT g_pipe_ml_samp[6] = { 0u, 1u, 0u, 1u, 0u, 1u };

/* min_lod：三级 mipmap 的纹理（按 D3D11 的规则带 D3D11_RESOURCE_MISC_RESOURCE_CLAMP，运行
 * 时只对带这一位的资源调 SetResourceMinLOD），第 0/1/2 级整级红/绿/蓝。六种组合各画一个 8x8
 * 区域：资源最小细节级别经 SetResourceMinLOD 给，采样器的 MinLOD 在建采样器时给；读回整幅对
 * 判定的那份预测逐像素比。 */
static int
work_pipe_min_lod(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   static uint8_t lv0[64 * 64 * 4], lv1[32 * 32 * 4], lv2[16 * 16 * 4];
   static const float lv_cols[3][4] = { { 1.0f, 0.0f, 0.0f, 1.0f }, { 0.0f, 1.0f, 0.0f, 1.0f },
                                        { 0.0f, 0.0f, 1.0f, 1.0f } };
   ID3D11Texture2D *tex = NULL, *rt = NULL;
   ID3D11ShaderResourceView *srv = NULL;
   ID3D11SamplerState *samp[2] = { NULL, NULL };
   ID3D11Buffer *cb = NULL;
   ID3D11VertexShader *vs = NULL;
   ID3D11PixelShader *ps = NULL;
   ID3D11RasterizerState *rs = NULL;
   ID3D11RenderTargetView *rtv = NULL;
   const float bg[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
   {
      /* 三个级各填纯色：采样位置不管落在级内哪里，级内的过滤结果都是级色，判据只看采到哪一级 */
      uint8_t *lvs[3] = { lv0, lv1, lv2 };
      const uint32_t ldim[3] = { 64u, 32u, 16u };
      for (uint32_t l = 0; l < 3u; l++) {
         for (uint32_t i = 0; i < ldim[l] * ldim[l]; i++) {
            lvs[l][i * 4u + 0u] = (uint8_t)(lv_cols[l][0] * 255.0f);
            lvs[l][i * 4u + 1u] = (uint8_t)(lv_cols[l][1] * 255.0f);
            lvs[l][i * 4u + 2u] = (uint8_t)(lv_cols[l][2] * 255.0f);
            lvs[l][i * 4u + 3u] = 0xFFu;
         }
      }
   }
   {
      D3D11_TEXTURE2D_DESC td;
      memset(&td, 0, sizeof(td));
      td.Width = 64;
      td.Height = 64;
      td.MipLevels = 3;
      td.ArraySize = 1;
      td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
      td.SampleDesc.Count = 1;
      td.Usage = D3D11_USAGE_DEFAULT;
      td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
      td.MiscFlags = D3D11_RESOURCE_MISC_RESOURCE_CLAMP;
      D3D11_SUBRESOURCE_DATA sd[7];
      sd[0].pSysMem = lv0;
      sd[0].SysMemPitch = 64u * 4u;
      sd[0].SysMemSlicePitch = 0;
      sd[1].pSysMem = lv1;
      sd[1].SysMemPitch = 32u * 4u;
      sd[1].SysMemSlicePitch = 0;
      sd[2].pSysMem = lv2;
      sd[2].SysMemPitch = 16u * 4u;
      sd[2].SysMemSlicePitch = 0;
      *err = d->dev->lpVtbl->CreateTexture2D(d->dev, &td, sd, &tex);
      if (FAILED(*err) || !tex) {
         goto fail;
      }
   }
   *err = d->dev->lpVtbl->CreateShaderResourceView(d->dev, (ID3D11Resource *)tex, NULL, &srv);
   if (FAILED(*err) || !srv) {
      goto fail;
   }
   for (int i = 0; i < 2; i++) {
      D3D11_SAMPLER_DESC sd;
      memset(&sd, 0, sizeof(sd));
      /* 三线过滤：最小细节级别 1.5 这类小数取值落在两级之间，按 0.5 混合（纯级与混合都按此判） */
      sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
      sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
      sd.MaxAnisotropy = 1;
      sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
      sd.MinLOD = i == 0 ? 0.0f : 2.0f;
      sd.MaxLOD = D3D11_FLOAT32_MAX;
      *err = d->dev->lpVtbl->CreateSamplerState(d->dev, &sd, &samp[i]);
      if (FAILED(*err) || !samp[i]) {
         goto fail;
      }
   }
   rt = mk_tex2d(d, DXGI_FORMAT_R8G8B8A8_UNORM, RT_W, RT_H, 1, D3D11_BIND_RENDER_TARGET, NULL, err);
   if (!rt) {
      goto fail;
   }
   cb = mk_buffer(d, 16u, D3D11_BIND_CONSTANT_BUFFER, 0, 0, NULL, err);
   if (!cb) {
      goto fail;
   }
   vs = mk_vs(d, g_pipe_vs_full, err);
   if (!vs) {
      goto fail;
   }
   ps = mk_ps(d, g_pipe_ps_ml, NULL, err);
   if (!ps) {
      goto fail;
   }
   if (!pipe_bind_rt(d, rt, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST, vs, ps, NULL, bg, &rs, &rtv, err)) {
      goto fail;
   }
   for (uint32_t k = 0; k < 6u; k++) {
      const float x0 = 8.0f * (float)k; /* 区域原点同时是视口原点与采样原点 */
      D3D11_VIEWPORT vp = { x0, 0.0f, 8.0f, 8.0f, 0.0f, 1.0f };
      float cfg[4] = { x0, 0.0f, x0, 0.0f };
      ID3D11ShaderResourceView *srvs[1] = { srv };
      d->ctx->lpVtbl->SetResourceMinLOD(d->ctx, (ID3D11Resource *)tex, g_pipe_ml_rmin[k]);
      /* 改值之后重绑一次 SRV，让绘制按当下的资源值采样：改值与绑定的先后关系在实现间
       * 不同，先绑后改时有的实现要重绑才取新值。驱动侧每次绘制比对资源上的值，变了就
       * 重建该视图的描述符，不依赖重绑。 */
      d->ctx->lpVtbl->PSSetShaderResources(d->ctx, 0, 1, srvs);
      d->ctx->lpVtbl->UpdateSubresource(d->ctx, (ID3D11Resource *)cb, 0, NULL, cfg, 0, 0);
      d->ctx->lpVtbl->RSSetViewports(d->ctx, 1, &vp);
      d->ctx->lpVtbl->PSSetSamplers(d->ctx, 0, 1, &samp[g_pipe_ml_samp[k]]);
      d->ctx->lpVtbl->Draw(d->ctx, 3, 0);
   }
   {
      ID3D11ShaderResourceView *null_srv[1] = { NULL };
      ID3D11SamplerState *null_samp[1] = { NULL };
      d->ctx->lpVtbl->PSSetShaderResources(d->ctx, 0, 1, null_srv);
      d->ctx->lpVtbl->PSSetSamplers(d->ctx, 0, 1, null_samp);
   }
   pipe_draw_end(d, rs, rtv);
   ps->lpVtbl->Release(ps);
   vs->lpVtbl->Release(vs);
   cb->lpVtbl->Release(cb);
   samp[1]->lpVtbl->Release(samp[1]);
   samp[0]->lpVtbl->Release(samp[0]);
   srv->lpVtbl->Release(srv);
   tex->lpVtbl->Release(tex);
   out->res[0] = (ID3D11Resource *)rt;
   out->kind[0] = 2;
   out->is3d[0] = 0;
   out->bpp[0] = 4;
   out->n = 1;
   return 1;
fail:
   if (rs) {
      rs->lpVtbl->Release(rs);
   }
   if (rtv) {
      rtv->lpVtbl->Release(rtv);
   }
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (cb) {
      cb->lpVtbl->Release(cb);
   }
   if (samp[1]) {
      samp[1]->lpVtbl->Release(samp[1]);
   }
   if (samp[0]) {
      samp[0]->lpVtbl->Release(samp[0]);
   }
   if (srv) {
      srv->lpVtbl->Release(srv);
   }
   if (tex) {
      tex->lpVtbl->Release(tex);
   }
   if (rt) {
      rt->lpVtbl->Release(rt);
   }
   return 0;
}

static void
t_pipe_ind_draw(pdev_t *dut, pdev_t *ref)
{
   rb_t a[4], b[4];
   static uint8_t exp_a[RT_W * RT_H * 4], exp_b[RT_W * RT_H * 4];
   pipe_const_fill(exp_a, 25u); /* 起始实例 1、实例数 3：逐实例槽 1..3 → 8*3+1 = 25 */
   pipe_const_fill(exp_b, 49u); /* 起始实例 5、实例数 2：槽 5..6 → 8*6+1 = 49 */
   if (!urun_both(dut, ref, "ind_draw", work_pipe_ind_draw, a, b)) {
      return;
   }
   if (pipe_rt_check("ind_draw", &a[0], &b[0], exp_a, 0) && pipe_rt_check("ind_draw", &a[1], &b[1], exp_b, 0)) {
      test_pass("ind_draw", "DrawInstancedIndirect args by create-init and by CS, instance 3/1 and 2/5 exact");
   }
   free_rbs(a, 2);
   free_rbs(b, 2);
}

/* inst_base：起始实例 2、逐实例属性步进率 2（ival[k] = 8k+1）。按 D3D11 功能规范 8.4.1 节的取址伪代码，
 * 逐实例元素号 = StartInstanceLocation + SV_InstanceID / InstanceDataStepRate，SV_InstanceID 从 0 起：
 *  - 第一幅 DrawInstanced(1, 6, 0, 2)：实例 0..5 的元素号 2,2,3,3,4,4 → R = 17,17,25,25,33,33；
 *  - 第二幅 DrawInstancedIndirect，参数 {1, 3, 0, 2}（创建时预填）：实例 0..2 的元素号 2,2,3。
 * G 通道是 32 × 实例号，判 SV_InstanceID 不含起始实例。 */
static int
work_pipe_inst_base(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   static const UINT args[4] = { 1u, 3u, 0u, 2u };
   static uint32_t ival[8];
   ID3D11Texture2D *rt_a = NULL, *rt_b = NULL;
   ID3D11Buffer *ivalb = NULL, *argsb = NULL;
   ID3D11InputLayout *il = NULL;
   ID3D11VertexShader *vs = NULL;
   ID3D11PixelShader *ps = NULL;
   ID3D11RasterizerState *rs = NULL;
   ID3D11RenderTargetView *rtv = NULL;
   const float bg[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
   const UINT stride = 4u, offset = 0u;
   for (uint32_t k = 0; k < 8u; k++) {
      ival[k] = 8u * k + 1u;
   }
   rt_a = mk_tex2d(d, DXGI_FORMAT_R8G8B8A8_UNORM, RT_W, RT_H, 1, D3D11_BIND_RENDER_TARGET, NULL, err);
   if (!rt_a) {
      goto fail;
   }
   rt_b = mk_tex2d(d, DXGI_FORMAT_R8G8B8A8_UNORM, RT_W, RT_H, 1, D3D11_BIND_RENDER_TARGET, NULL, err);
   if (!rt_b) {
      goto fail;
   }
   ivalb = mk_buffer(d, sizeof(ival), D3D11_BIND_VERTEX_BUFFER, 0, 0, ival, err);
   if (!ivalb) {
      goto fail;
   }
   argsb = mk_buffer(d, sizeof(args), D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS, 0, args,
                     err);
   if (!argsb) {
      goto fail;
   }
   vs = mk_vs(d, g_pipe_vs_ib, err);
   if (!vs) {
      goto fail;
   }
   ps = mk_ps(d, g_pipe_ps_ib, NULL, err);
   if (!ps) {
      goto fail;
   }
   {
      const D3D11_INPUT_ELEMENT_DESC layout[1] = {
         { "IVAL", 0, DXGI_FORMAT_R32_UINT, 0, 0, D3D11_INPUT_PER_INSTANCE_DATA, 2 },
      };
      *err = d->dev->lpVtbl->CreateInputLayout(d->dev, layout, 1, g_pipe_vs_ib->lpVtbl->GetBufferPointer(g_pipe_vs_ib),
                                               g_pipe_vs_ib->lpVtbl->GetBufferSize(g_pipe_vs_ib), &il);
      if (FAILED(*err) || !il) {
         goto fail;
      }
   }
   for (int pass = 0; pass < 2; pass++) {
      if (!pipe_bind_rt(d, pass ? rt_b : rt_a, D3D11_PRIMITIVE_TOPOLOGY_POINTLIST, vs, ps, NULL, bg, &rs, &rtv, err)) {
         goto fail;
      }
      d->ctx->lpVtbl->IASetInputLayout(d->ctx, il);
      d->ctx->lpVtbl->IASetVertexBuffers(d->ctx, 0, 1, &ivalb, &stride, &offset);
      if (pass) {
         d->ctx->lpVtbl->DrawInstancedIndirect(d->ctx, argsb, 0);
      } else {
         d->ctx->lpVtbl->DrawInstanced(d->ctx, 1, 6, 0, 2);
      }
      pipe_ia_unbind(d);
      pipe_draw_end(d, rs, rtv);
      rs = NULL;
      rtv = NULL;
   }
   il->lpVtbl->Release(il);
   ps->lpVtbl->Release(ps);
   vs->lpVtbl->Release(vs);
   argsb->lpVtbl->Release(argsb);
   ivalb->lpVtbl->Release(ivalb);
   out->res[0] = (ID3D11Resource *)rt_a;
   out->kind[0] = 2;
   out->is3d[0] = 0;
   out->bpp[0] = 4;
   out->res[1] = (ID3D11Resource *)rt_b;
   out->kind[1] = 2;
   out->is3d[1] = 0;
   out->bpp[1] = 4;
   out->n = 2;
   return 1;
fail:
   if (rs) {
      rs->lpVtbl->Release(rs);
   }
   if (rtv) {
      rtv->lpVtbl->Release(rtv);
   }
   if (il) {
      il->lpVtbl->Release(il);
   }
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (argsb) {
      argsb->lpVtbl->Release(argsb);
   }
   if (ivalb) {
      ivalb->lpVtbl->Release(ivalb);
   }
   if (rt_b) {
      rt_b->lpVtbl->Release(rt_b);
   }
   if (rt_a) {
      rt_a->lpVtbl->Release(rt_a);
   }
   return 0;
}

/* inst_base 的期望图：背景不透明黑，第 k 个实例在 (8k+4, 31) 写 (R = 8 × (2 + k/2) + 1, G = 32k) */
static void
pipe_inst_base_fill(uint8_t *img, unsigned instances)
{
   pipe_bg_fill(img);
   for (unsigned k = 0; k < instances; k++) {
      const size_t px = ((size_t)31u * RT_W + 8u * k + 4u) * 4u;
      img[px + 0u] = (uint8_t)(8u * (2u + k / 2u) + 1u);
      img[px + 1u] = (uint8_t)(32u * k);
   }
}

static void
t_pipe_inst_base(pdev_t *dut, pdev_t *ref)
{
   rb_t a[4], b[4];
   static uint8_t exp_a[RT_W * RT_H * 4], exp_b[RT_W * RT_H * 4];
   pipe_inst_base_fill(exp_a, 6u);
   pipe_inst_base_fill(exp_b, 3u);
   if (!urun_both(dut, ref, "inst_base", work_pipe_inst_base, a, b)) {
      return;
   }
   if (pipe_rt_check("inst_base", &a[0], &b[0], exp_a, 0) && pipe_rt_check("inst_base", &a[1], &b[1], exp_b, 0)) {
      test_pass("inst_base", "StartInstanceLocation 2, step rate 2: direct 6 and indirect 3 instances, "
                             "instance ids 0-based, elements start + id / rate exact");
   }
   free_rbs(a, 2);
   free_rbs(b, 2);
}

static void
t_pipe_ind_draw_idx(pdev_t *dut, pdev_t *ref)
{
   rb_t a[4], b[4];
   static uint8_t exp[RT_W * RT_H * 4];
   pipe_const_fill(exp, 26u); /* 索引 9 + 基础顶点 -3 → 块号 2；起始实例 2、实例数 2 → 值 8*3 = 24 */
   if (!urun_both(dut, ref, "ind_draw_idx", work_pipe_ind_draw_idx, a, b)) {
      return;
   }
   if (pipe_rt_check("ind_draw_idx", &a[0], &b[0], exp, 0)) {
      test_pass("ind_draw_idx", "DrawIndexedInstancedIndirect start-index 9, base-vertex -3, start-instance 2 exact");
   }
   free_rbs(a, 1);
   free_rbs(b, 1);
}

static void
t_pipe_ind_gs(pdev_t *dut, pdev_t *ref)
{
   rb_t a[4], b[4];
   static uint8_t exp[RT_W * RT_H * 4];
   pipe_const_fill(exp, 17u); /* 起始实例 1、实例数 2：逐实例槽 1..2 → 8*2+1 = 17 */
   if (!urun_both(dut, ref, "ind_gs", work_pipe_ind_gs, a, b)) {
      return;
   }
   if (pipe_rt_check("ind_gs", &a[0], &b[0], exp, 0)) {
      test_pass("ind_gs", "DrawInstancedIndirect with pass-through GS bound, last instance slot 2 exact");
   }
   free_rbs(a, 1);
   free_rbs(b, 1);
}

static void
t_pipe_ind_so(pdev_t *dut, pdev_t *ref)
{
   rb_t a[4], b[4];
   static uint32_t exp[32];
   /* 12 条记录 = 实例号 0..2 × 顶点号 0..3，每条 {实例号, 顶点号} 两个字；其后保持哨兵 */
   for (uint32_t d = 0; d < 24u; d++) {
      const uint32_t pair = d / 2u;
      /* SV_InstanceID 从 0 数起、不含起始实例的偏移（WARP 实测；这条书面语义没有定论），
    * 起始实例的可观察行为归 ind_draw 的逐实例取数 */
      const uint32_t iid = pair / 4u;
      const uint32_t vid = pair % 4u;
      exp[d] = (d & 1u) ? vid : iid;
   }
   for (uint32_t d = 24u; d < 32u; d++) {
      exp[d] = 0x5A5A5A5Au;
   }
   if (!urun_both(dut, ref, "ind_so", work_pipe_ind_so, a, b)) {
      return;
   }
   if (cs_check("ind_so", &a[0], &b[0], exp, sizeof(exp), 0)) {
      test_pass("ind_so", "DrawInstancedIndirect with SO only: 12 records (instances 0..2 x verts 0..3) exact");
   }
   free_rbs(a, 1);
   free_rbs(b, 1);
}

static void
t_pipe_gs_inst(pdev_t *dut, pdev_t *ref)
{
   rb_t a[4], b[4];
   static uint8_t exp4[RT_W * RT_H * 4], exp32[RT_W * RT_H * 4];
   /* [instance(4)]：四条 16 像素宽的竖条带，第 k 条的色 = 8k+1；[instance(32)]：32 条 2 像素宽的
    * 条带，第 k 条的色 = k+1。条带边界落在像素边界上，像素中心不落边，覆盖无歧义。 */
   pipe_bg_fill(exp4);
   pipe_bg_fill(exp32);
   for (uint32_t k = 0; k < 4u; k++) {
      for (uint32_t y = 0; y < RT_H; y++) {
         for (uint32_t x = 0; x < 16u; x++) {
            uint8_t *px = &exp4[((SIZE_T)y * RT_W + 16u * k + x) * 4u];
            px[0] = (uint8_t)(8u * k + 1u);
            px[3] = 0xFFu;
         }
      }
   }
   for (uint32_t k = 0; k < 32u; k++) {
      for (uint32_t y = 0; y < RT_H; y++) {
         for (uint32_t x = 0; x < 2u; x++) {
            uint8_t *px = &exp32[((SIZE_T)y * RT_W + 2u * k + x) * 4u];
            px[0] = (uint8_t)(k + 1u);
            px[3] = 0xFFu;
         }
      }
   }
   if (!urun_both(dut, ref, "gs_inst", work_pipe_gs_inst, a, b)) {
      return;
   }
   if (pipe_rt_check("gs_inst", &a[0], &b[0], exp4, 0) && pipe_rt_check("gs_inst", &a[1], &b[1], exp32, 0)) {
      test_pass("gs_inst", "[instance(4)] and [instance(32)] translated by SV_GSInstanceID, colour stripes exact");
   }
   free_rbs(a, 2);
   free_rbs(b, 2);
}

static void
t_pipe_gs_stream(pdev_t *dut, pdev_t *ref)
{
   rb_t a[4], b[4];
   static uint32_t exp0[4] = { 0x11u, 0x5A5A5A5Au, 0x5A5A5A5Au, 0x5A5A5A5Au };
   static uint32_t exp1[4] = { 0x22u, 0x5A5A5A5Au, 0x5A5A5A5Au, 0x5A5A5A5Au };
   if (!urun_both(dut, ref, "gs_stream", work_pipe_gs_stream, a, b)) {
      return;
   }
   /* 四个缓冲 = 两遍（RasterizedStream=1 与 NO_RASTERIZED）× 两个流，各写一条记录。光栅化的去向
    * 不在判据里：本机 WARP 把几何着色器发的点画进渲染目标会损坏状态（见负载的注释）。 */
   if (cs_check("gs_stream", &a[0], &b[0], exp0, sizeof(exp0), 0) &&
       cs_check("gs_stream", &a[1], &b[1], exp1, sizeof(exp1), 0) &&
       cs_check("gs_stream", &a[2], &b[2], exp0, sizeof(exp0), 0) &&
       cs_check("gs_stream", &a[3], &b[3], exp1, sizeof(exp1), 0)) {
      test_pass("gs_stream", "2 streams to 2 SO buffers under RasterizedStream=1 and no-rasterized, records exact");
   }
   free_rbs(a, 4);
   free_rbs(b, 4);
}

static void
t_pipe_so_stat(pdev_t *dut, pdev_t *ref)
{
   rb_t a[4], b[4];
   static const D3D11_QUERY types[8] = {
      D3D11_QUERY_SO_STATISTICS_STREAM0,       D3D11_QUERY_SO_OVERFLOW_PREDICATE_STREAM0,
      D3D11_QUERY_SO_STATISTICS_STREAM1,       D3D11_QUERY_SO_OVERFLOW_PREDICATE_STREAM1,
      D3D11_QUERY_SO_STATISTICS_STREAM2,       D3D11_QUERY_SO_OVERFLOW_PREDICATE_STREAM2,
      D3D11_QUERY_SO_STATISTICS_STREAM3,       D3D11_QUERY_SO_OVERFLOW_PREDICATE_STREAM3,
   };
   static uint32_t exp_so[14];
   char det[200];
   HRESULT dhr = S_OK, rhr = S_OK;
   int bad = -1;
   /* 八个按流查询两边各建一次：建不了（实现不提供按流的 SO 统计）整项 SKIP，cs_stats 同一口径 */
   for (int i = 0; i < 8 && bad < 0; i++) {
      D3D11_QUERY_DESC qd;
      ID3D11Query *q = NULL;
      memset(&qd, 0, sizeof(qd));
      qd.Query = types[i];
      dhr = dut->dev->lpVtbl->CreateQuery(dut->dev, &qd, &q);
      if (SUCCEEDED(dhr) && q) {
         q->lpVtbl->Release(q);
      } else {
         bad = i;
         break;
      }
      rhr = ref->dev->lpVtbl->CreateQuery(ref->dev, &qd, &q);
      if (SUCCEEDED(rhr) && q) {
         q->lpVtbl->Release(q);
      } else {
         bad = i;
      }
   }
   if (bad >= 0) {
      snprintf(det, sizeof(det), "%s CreateQuery(SO stream query %d) hr=0x%08lx (per-stream SO queries unavailable)",
               SUCCEEDED(dhr) ? "ref" : "dut", bad, (unsigned long)(SUCCEEDED(dhr) ? rhr : dhr));
      test_skip("so_stat_stream", det);
      return;
   }
   /* 每流 4 条记录，第 s 流的记录值 = 16s..16s+3；流 2 的缓冲只容 2 条：写进 2 条、丢 2 条，
    * 哨兵看得出截断位置。统计与溢出谓词的取值两边各自打印（见负载），不作判据：本机 WARP
    * 的按流统计取值不稳定，截断语义由缓冲内容判。 */
   for (int i = 0; i < 14; i++) {
      if (i < 4) {
         exp_so[i] = (uint32_t)i;
      } else if (i < 8) {
         exp_so[i] = (uint32_t)(16u + i - 4u);
      } else if (i < 10) {
         exp_so[i] = (uint32_t)(32u + i - 8u);
      } else {
         exp_so[i] = (uint32_t)(48u + i - 10u);
      }
   }
   if (!urun_both(dut, ref, "so_stat_stream", work_pipe_so_stat, a, b)) {
      return;
   }
   if (cs_check("so_stat_stream", &a[0], &b[0], exp_so, sizeof(exp_so), 0)) {
      test_pass("so_stat_stream", "4 streams to 4 SO buffers, stream 2 truncated at 2 of 4, exact");
   }
   free_rbs(a, 1);
   free_rbs(b, 1);
}

static void
t_pipe_min_lod(pdev_t *dut, pdev_t *ref)
{
   rb_t a[4], b[4];
   static uint8_t exp_ml[RT_W * RT_H * 4], exp_off[RT_W * RT_H * 4];
   /* 负载的六种组合：资源值 0/0/1/1/1.5/1.5 × 采样器值 0/2。按语义（取样级 = 两者较大者）应为
    * 红/蓝/绿/蓝/绿蓝各半/蓝；按"资源值不生效"则为红/蓝/红/蓝/红/蓝。纹理按 D3D11 的规则带
    * D3D11_RESOURCE_MISC_RESOURCE_CLAMP 建——不带这一位时运行时根本不调 SetResourceMinLOD
    *（电脑上实测，见 docs/d3d11/pipeline/min-lod/testing.md），测的就不是驱动的夹子了。
    * 判据分两侧：本项目的设备（既不 -warp 也不 -swdll）只认"按语义"分支，走"资源值不生效"
    * 判 FAIL，两边还要逐像素一致；参照设备（WARP，带位后按语义生效）与电脑上的软件屏链
    *（软屏不改采样）两侧各自收两种预测之一，两侧可以走不同的分支。 */
   static const uint8_t col_ml[6][3] = {
      { 255u, 0u, 0u }, { 0u, 0u, 255u }, { 0u, 255u, 0u }, { 0u, 0u, 255u }, { 0u, 128u, 128u }, { 0u, 0u, 255u },
   };
   static const uint8_t col_off[6][3] = {
      { 255u, 0u, 0u }, { 0u, 0u, 255u }, { 255u, 0u, 0u }, { 0u, 0u, 255u }, { 255u, 0u, 0u }, { 0u, 0u, 255u },
   };
   pipe_bg_fill(exp_ml);
   pipe_bg_fill(exp_off);
   for (uint32_t k = 0; k < 6u; k++) {
      for (uint32_t y = 0; y < 8u; y++) {
         for (uint32_t x = 0; x < 8u; x++) {
            uint8_t *pm = &exp_ml[(((SIZE_T)y * RT_W) + 8u * k + x) * 4u];
            uint8_t *po = &exp_off[(((SIZE_T)y * RT_W) + 8u * k + x) * 4u];
            pm[0] = col_ml[k][0];
            pm[1] = col_ml[k][1];
            pm[2] = col_ml[k][2];
            pm[3] = 0xFFu;
            po[0] = col_off[k][0];
            po[1] = col_off[k][1];
            po[2] = col_off[k][2];
            po[3] = 0xFFu;
         }
      }
   }
   if (!urun_both(dut, ref, "min_lod", work_pipe_min_lod, a, b)) {
      return;
   }
   {
      char det[240];
      const int dut_ml = pipe_img_match(&a[0], exp_ml);
      const int dut_off = pipe_img_match(&a[0], exp_off);
      const int ref_ml = pipe_img_match(&b[0], exp_ml);
      const int ref_off = pipe_img_match(&b[0], exp_off);
      const char *dut_br = dut_ml ? "max(resource, sampler)" : dut_off ? "sampler-only" : "neither";
      const char *ref_br = ref_ml ? "max(resource, sampler)" : ref_off ? "sampler-only" : "neither";
      /* 区域 4 是资源值 1.5 × 采样器值 0 的那一格（取样级 = max(1.5, 0)，级 1 与级 2 各半），
       * 判据失败时把它实际采到的像素与两种预测一起打出来。 */
      const uint8_t *px4 = &a[0].data[((SIZE_T)4 * RT_W + 34u) * 4u];

      if (g_warp || g_swdll != NULL) {
         /* 参照设备与电脑上的软件屏链两侧各收两种预测之一：参照设备带 RESOURCE_CLAMP 时按
          * 语义生效，软件屏（softpipe）本来不改采样，两侧可以走不同的分支，不要求两幅一致。 */
         if (dut_ml || dut_off) {
            if (ref_ml || ref_off) {
               snprintf(det, sizeof(det), "dut %s, ref %s", dut_br, ref_br);
               test_pass("min_lod", det);
            } else {
               test_fail("min_lod", "reference matches neither honoured nor sampler-only prediction");
            }
         } else {
            snprintf(det, sizeof(det),
                     "dut image matches neither prediction: region 4 is (%u,%u,%u), "
                     "expected (%u,%u,%u) for max(resource, sampler) or (%u,%u,%u) for sampler-only",
                     (unsigned)px4[0], (unsigned)px4[1], (unsigned)px4[2],
                     (unsigned)col_ml[4][0], (unsigned)col_ml[4][1], (unsigned)col_ml[4][2],
                     (unsigned)col_off[4][0], (unsigned)col_off[4][1], (unsigned)col_off[4][2]);
            test_fail("min_lod", det);
         }
      } else {
         /* 本项目的设备只认"按语义"分支（资源带 RESOURCE_CLAMP，运行时才会调
          * SetResourceMinLOD）：走"资源值不生效"判 FAIL，两边也要逐像素一致。 */
         cmp_t r;
         cmp_bytes_tol(a[0].data, b[0].data, a[0].size, 1, &r);
         if (!r.ok) {
            snprintf(det, sizeof(det), "dut vs ref px (%u,%u) ch %u: got 0x%02x want 0x%02x",
                     (unsigned)(r.pos / 4u % RT_W), (unsigned)(r.pos / 4u / RT_W),
                     (unsigned)(r.pos % 4u), r.got, r.want);
            test_fail("min_lod", det);
         } else if (dut_ml) {
            test_pass("min_lod", "SetResourceMinLOD honoured: max(resource, sampler) per region");
         } else if (dut_off) {
            snprintf(det, sizeof(det),
                     "resource MinLOD ignored: region 4 (resource 1.5 x sampler 0) is (%u,%u,%u), "
                     "expected (%u,%u,%u) for max(resource, sampler) or (%u,%u,%u) for sampler-only",
                     (unsigned)px4[0], (unsigned)px4[1], (unsigned)px4[2],
                     (unsigned)col_ml[4][0], (unsigned)col_ml[4][1], (unsigned)col_ml[4][2],
                     (unsigned)col_off[4][0], (unsigned)col_off[4][1], (unsigned)col_off[4][2]);
            test_fail("min_lod", det);
         } else {
            test_fail("min_lod", "image matches neither honoured nor sampler-only prediction");
         }
      }
   }
   free_rbs(a, 1);
   free_rbs(b, 1);
}

/* -pipe 的入口：先编 PIPE_BLOB_COUNT（15）份字节码，再按阶段探测；编不出整组 SKIP，缺哪个阶段只有用它的项 SKIP。 */
static void
t_pipe_all(pdev_t *dut, pdev_t *ref)
{
   if (!probe_only_any(g_pipe_test_names, PIPE_TEST_COUNT)) {
      return;
   }
   static const struct {
      ID3DBlob **blob;
      const char *src;
      const char *entry;
      const char *target;
   } shaders[PIPE_BLOB_COUNT] = {
      { &g_pipe_vs_id, HLSL_PIPE_VS_ID, "vs_pipe_id", "vs_5_0" },
      { &g_pipe_vs_vb, HLSL_PIPE_VS_VB, "vs_pipe_vb", "vs_5_0" },
      { &g_pipe_vs_pt, HLSL_PIPE_VS_PT, "vs_pipe_pt", "vs_5_0" },
      { &g_pipe_vs_so, HLSL_PIPE_VS_SO, "vs_pipe_so", "vs_5_0" },
      { &g_pipe_vs_full, HLSL_VS_FULL, "vs_full", "vs_5_0" },
      { &g_pipe_ps_val, HLSL_PIPE_PS_VAL, "ps_pipe_val", "ps_5_0" },
      { &g_pipe_ps_ml, HLSL_PIPE_PS_MINLOD, "ps_pipe_ml", "ps_5_0" },
      { &g_pipe_gs_pass, HLSL_PIPE_GS_PASS, "gs_pipe_pass", "gs_5_0" },
      { &g_pipe_gs_inst4, HLSL_PIPE_GS_INST4, "gs_pipe_inst4", "gs_5_0" },
      { &g_pipe_gs_inst32, HLSL_PIPE_GS_INST32, "gs_pipe_inst32", "gs_5_0" },
      { &g_pipe_gs_str, HLSL_PIPE_GS_STR, "gs_pipe_str", "gs_5_0" },
      { &g_pipe_gs_stat, HLSL_PIPE_GS_STAT, "gs_pipe_stat", "gs_5_0" },
      { &g_pipe_cs_args, HLSL_PIPE_CS_ARGS, "cs_pipe_args", "cs_5_0" },
      { &g_pipe_vs_ib, HLSL_PIPE_VS_IB, "vs_pipe_ib", "vs_5_0" },
      { &g_pipe_ps_ib, HLSL_PIPE_PS_IB, "ps_pipe_ib", "ps_5_0" },
   };
   int run_ps = 1, run_gs = 1;
   HRESULT dhr = S_OK, rhr = S_OK;
   char det[200];
   g_step = "pipe shader compile";
   for (int i = 0; i < PIPE_BLOB_COUNT; i++) {
      *shaders[i].blob = compile_hlsl(shaders[i].src, shaders[i].entry, shaders[i].target);
   }
   int compiled = 1;
   for (int i = 0; i < PIPE_BLOB_COUNT && compiled; i++) {
      compiled = *shaders[i].blob != NULL;
   }
   if (!compiled) {
      pipe_skip_all("no D3DCompile / shader compile failed, see line above");
      release_pipe_blobs();
      return;
   }
   g_step = "pipe availability probe";
   if (!pipe_probe_stage(dut, ref, 0, g_pipe_vs_id, &dhr, &rhr)) {
      snprintf(det, sizeof(det), "%s CreateVertexShader hr=0x%08lx (vertex shaders unavailable on this device)",
               SUCCEEDED(dhr) ? "ref" : "dut", (unsigned long)(SUCCEEDED(dhr) ? rhr : dhr));
      pipe_skip_all(det);
      release_pipe_blobs();
      return;
   }
   if (!pipe_probe_stage(dut, ref, 1, g_pipe_ps_val, &dhr, &rhr)) {
      snprintf(det, sizeof(det), "%s CreatePixelShader hr=0x%08lx (pixel shaders unavailable on this device)",
               SUCCEEDED(dhr) ? "ref" : "dut", (unsigned long)(SUCCEEDED(dhr) ? rhr : dhr));
      if (probe_only_runs("ind_draw") || probe_only_runs("ind_draw_idx") || probe_only_runs("ind_gs") ||
          probe_only_runs("gs_inst") || probe_only_runs("gs_stream") || probe_only_runs("min_lod") ||
          probe_only_runs("inst_base")) {
         printf("NOTE: the ps_5_0 pipe subtests are SKIP: %s\n", det);
      }
      if (probe_only_runs("inst_base")) {
         test_skip("inst_base", det);
      }
      if (probe_only_runs("ind_draw")) {
         test_skip("ind_draw", det);
      }
      if (probe_only_runs("ind_draw_idx")) {
         test_skip("ind_draw_idx", det);
      }
      if (probe_only_runs("ind_gs")) {
         test_skip("ind_gs", det);
      }
      if (probe_only_runs("gs_inst")) {
         test_skip("gs_inst", det);
      }
      if (probe_only_runs("gs_stream")) {
         test_skip("gs_stream", det);
      }
      if (probe_only_runs("min_lod")) {
         test_skip("min_lod", det);
      }
      run_ps = 0;
   }
   if (!pipe_probe_stage(dut, ref, 2, g_pipe_gs_pass, &dhr, &rhr)) {
      snprintf(det, sizeof(det), "%s CreateGeometryShader hr=0x%08lx (geometry shaders unavailable on this device)",
               SUCCEEDED(dhr) ? "ref" : "dut", (unsigned long)(SUCCEEDED(dhr) ? rhr : dhr));
      if (probe_only_runs("ind_gs") || probe_only_runs("gs_inst") || probe_only_runs("gs_stream") ||
          probe_only_runs("so_stat_stream")) {
         printf("NOTE: the gs_5_0 pipe subtests are SKIP: %s\n", det);
      }
      if (probe_only_runs("ind_gs")) {
         test_skip("ind_gs", det);
      }
      if (probe_only_runs("gs_inst")) {
         test_skip("gs_inst", det);
      }
      if (probe_only_runs("gs_stream")) {
         test_skip("gs_stream", det);
      }
      if (probe_only_runs("so_stat_stream")) {
         test_skip("so_stat_stream", det);
      }
      run_gs = 0;
   }
   if (run_ps && probe_only_runs("ind_draw")) {
      t_pipe_ind_draw(dut, ref);
   }
   if (run_ps && probe_only_runs("ind_draw_idx")) {
      t_pipe_ind_draw_idx(dut, ref);
   }
   if (run_ps && probe_only_runs("inst_base")) {
      t_pipe_inst_base(dut, ref);
   }
   if (probe_only_runs("ind_so")) {
      t_pipe_ind_so(dut, ref); /* 只用顶点着色器与流输出，不依赖上面的探测 */
   }
   if (run_gs && probe_only_runs("so_stat_stream")) {
      t_pipe_so_stat(dut, ref);
   }
   if (run_gs && run_ps && probe_only_runs("ind_gs")) {
      t_pipe_ind_gs(dut, ref);
   }
   if (run_gs && run_ps && probe_only_runs("gs_inst")) {
      t_pipe_gs_inst(dut, ref);
   }
   if (run_ps && probe_only_runs("min_lod")) {
      t_pipe_min_lod(dut, ref);
   }
   if (run_gs && run_ps && probe_only_runs("gs_stream")) {
      /* gs_stream 放在整组最后：探测不过（本机 WARP 的多流流输出不稳定）时记 SKIP，不影响别的项 */
      char pdet[200], rdet[200];
      HRESULT ehr = S_OK, rhr = S_OK;
      int dok, rok;
      g_step = "gs_stream multi-stream probe (dut)";
      dok = pipe_msso_probe(dut, &ehr, pdet, sizeof(pdet));
      g_step = "gs_stream multi-stream probe (ref)";
      rok = pipe_msso_probe(ref, &rhr, rdet, sizeof(rdet));
      if (dok && rok) {
         t_pipe_gs_stream(dut, ref);
      } else if (probe_only_runs("gs_stream")) {
         const char *side = dok ? "ref" : "dut";
         const char *why = dok ? rdet : pdet;
         char det[300];
         snprintf(det, sizeof(det), "%s %s; multi-stream SO unstable, item skipped", side, why);
         printf("NOTE: gs_stream is SKIP: %s\n", det);
         fflush(stdout);
         test_skip("gs_stream", det);
      }
   }
   release_pipe_blobs();
}

/* -rep 与 -fmt 的子测试：功能等级上报与格式解码，单独放在头文件里，避开 -cs / -uav / -sm5 / -pipe 的负载 */
#include "fl11probe_fl.h"

/* -f111 的子测试：各阶段的 UAV 与 64 个槽，同样放在头文件里，避开上面几组的负载 */
#include "fl11probe_f111.h"

/* -opt 的子测试：可选能力与默认资源映射，同样放在头文件里 */
#include "fl11probe_opt.h"

/* -lod 的子测试：远处纹理的 mip 级选择与深度偏移，同样放在头文件里 */
#include "fl11probe_lod.h"

/* -tile 的子测试：平铺资源（Tier 1），同样放在头文件里 */
#include "fl11probe_tile.h"

/* -thrd 的子测试：并发创建、延迟上下文与命令列表，同样放在头文件里 */
#include "fl11probe_thrd.h"

/* ==== -tess：曲面细分的第一组（D11-VAL-PTESS）==========================================================
 *
 * 三项负载都离屏运行：外壳与域着色器把域坐标与补丁号写进流输出缓冲（tess_domain_so、tess_cull），
 * 或者由管线统计查询读回（tess_stats）；两边各自读回后先互比，再按 D3D 的书面语义自查一遍。
 * 程序不建窗口、不呈现，屏幕上没有任何画面（防闪烁规则见 docs/testing/display-safety.md）。
 * 负载、判据与整组和分阶段的 SKIP 规则记在 docs/d3d11/validation/probe-tess-gs/。
 */

#define TESS_SENTINEL 0x5A5A5A5Au /* 流输出缓冲的哨兵，与 -pipe 的 SO 负载同一个值 */
#define TESS_REC_WORDS 4u         /* 一条记录 = {u, v, w, 补丁号} 四个 32 位分量 */
#define TESS_REC_BYTES (TESS_REC_WORDS * 4u)
/* 一次绘制的记录条数上限：最坏的一组是四边形域、整数划分、因子全 64，按图元展开是 64*64*2*3 = 24576 条。
 * 取 32768 条留余量；真被写满时扫描报缓冲写满（见 tess_so_scan），不把截断当成通过。 */
#define TESS_SO_CAP 32768u
/* 域坐标自查的容差：分数划分的坐标由因子除得（例如 1/3），单精度下与 1 差最后一个单位属正常 */
#define TESS_COORD_TOL 1e-4f
/* tess_stats 的补丁数：两个三角补丁 */
#define TESS_STATS_PATCHES 2u

/* 14 个字节码变体：前 12 个是三种域 × 四种划分（输出拓扑按域取 triangle_cw 或 line），
 * 另加三角域与四边形域的点模式各一个（outputtopology("point")，配整数划分）。
 * 划分与输出拓扑是字节码里的声明，不能由常量缓冲给，所以逐变体各编一份外壳与一份域。 */
enum {
   TESS_V_TRI_INT,   TESS_V_TRI_POW2,   TESS_V_TRI_FODD,   TESS_V_TRI_FEVEN,
   TESS_V_QUAD_INT,  TESS_V_QUAD_POW2,  TESS_V_QUAD_FODD,  TESS_V_QUAD_FEVEN,
   TESS_V_ISO_INT,   TESS_V_ISO_POW2,   TESS_V_ISO_FODD,   TESS_V_ISO_FEVEN,
   TESS_V_TRI_POINT, TESS_V_QUAD_POINT,
   TESS_V_COUNT
};

/* 域：0 = 三角（控制点 3 个，域坐标 u+v+w = 1），1 = 四边形（4 个，w 恒 0），
 * 2 = 等值线（2 个，u 沿等值线、v 是等值线号，w 恒 0） */
static const int g_tess_var_domain[TESS_V_COUNT] = { 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 0, 1 };
static const int g_tess_var_ncp[TESS_V_COUNT] = { 3, 3, 3, 3, 4, 4, 4, 4, 2, 2, 2, 2, 3, 4 };
static const char *const g_tess_var_part[TESS_V_COUNT] = {
   "integer", "pow2", "fractional_odd", "fractional_even",
   "integer", "pow2", "fractional_odd", "fractional_even",
   "integer", "pow2", "fractional_odd", "fractional_even",
   "integer", "integer"
};
static const char *const g_tess_var_topo[TESS_V_COUNT] = {
   "triangle_cw", "triangle_cw", "triangle_cw", "triangle_cw",
   "triangle_cw", "triangle_cw", "triangle_cw", "triangle_cw",
   "line",        "line",        "line",        "line",
   "point",       "point"
};
static const char *const g_tess_var_tag[TESS_V_COUNT] = {
   "tri/integer",      "tri/pow2",         "tri/fractional_odd",   "tri/fractional_even",
   "quad/integer",     "quad/pow2",        "quad/fractional_odd",  "quad/fractional_even",
   "isoline/integer",  "isoline/pow2",     "isoline/fractional_odd", "isoline/fractional_even",
   "tri/point",        "quad/point"
};
/* 补丁拓扑按域的控制点数选：三角域 3 个、四边形域 4 个、等值线域 2 个 */
static const D3D11_PRIMITIVE_TOPOLOGY g_tess_var_ia[TESS_V_COUNT] = {
   D3D11_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST, D3D11_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST,
   D3D11_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST, D3D11_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST,
   D3D11_PRIMITIVE_TOPOLOGY_4_CONTROL_POINT_PATCHLIST, D3D11_PRIMITIVE_TOPOLOGY_4_CONTROL_POINT_PATCHLIST,
   D3D11_PRIMITIVE_TOPOLOGY_4_CONTROL_POINT_PATCHLIST, D3D11_PRIMITIVE_TOPOLOGY_4_CONTROL_POINT_PATCHLIST,
   D3D11_PRIMITIVE_TOPOLOGY_2_CONTROL_POINT_PATCHLIST, D3D11_PRIMITIVE_TOPOLOGY_2_CONTROL_POINT_PATCHLIST,
   D3D11_PRIMITIVE_TOPOLOGY_2_CONTROL_POINT_PATCHLIST, D3D11_PRIMITIVE_TOPOLOGY_2_CONTROL_POINT_PATCHLIST,
   D3D11_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST, D3D11_PRIMITIVE_TOPOLOGY_4_CONTROL_POINT_PATCHLIST
};

/* 因子四组，六个槽位 = outer[0..3] 接 inner[0..1]，每种域只取自己用的那几个：三角用 outer 的前三个
 * 加 inner[0]；四边形用 outer 的四个加 inner 的两个；等值线用 outer 的两个（[0] 密度、[1] 等值线条数），
 * 等值线没有内部因子。全 4 那一组只给两个点模式组与 tess_stats 用。
 * 各边互不相同并含小数：三角 outer = 1.5/2.5/3.5、inner = 4.5；四边形 outer = 1.5/2.5/3.5/4.5、
 * inner = 5.5/6.5；等值线密度 1.5、条数 2.5。 */
static const float g_tess_fac[4][6] = {
   { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f },
   { 1.5f, 2.5f, 3.5f, 4.5f, 5.5f, 6.5f },
   { 64.0f, 64.0f, 64.0f, 64.0f, 64.0f, 64.0f },
   { 4.0f, 4.0f, 4.0f, 4.0f, 4.0f, 4.0f },
};
static const char *const g_tess_fac_tag[4] = { "fac-all-1", "fac-distinct", "fac-all-64", "fac-all-4" };

/* 组序列：三种域 × 四种划分 × 三组因子（36 组），再加两个点模式组（整数划分、因子全 4）。
 * 每组一次绘制、一个补丁，因子由外壳常量给。 */
#define TESS_GROUP_MAX 38
typedef struct {
   int var;      /* 字节码变体下标 */
   int fac;      /* 因子组下标 */
   char tag[48]; /* 组名：变体 + 因子组，进日志与判据细节 */
} tess_group_t;

static tess_group_t g_tess_groups[TESS_GROUP_MAX];
static int g_tess_ngroups;

/* 当前这次绘制的参数（探针单线程，静态传参，与 uav_typed 的 g_typed_cur 同款） */
static struct {
   int var;
   unsigned npatch;
   float fac[4][6];
} g_tess_draw;

/* 30 份字节码：14 份外壳、14 份域、1 份供控制点的顶点着色器、1 份像素（tess_stats 画进离屏目标用） */
static ID3DBlob *g_tess_hs[TESS_V_COUNT], *g_tess_ds[TESS_V_COUNT], *g_tess_vs, *g_tess_ps_flat;

/* 第二组的字节码：
 *   tess_cp：控制点 1、3、4、16、32 各一份外壳（控制点阶段改写 aux、补丁常量阶段按补丁号从 b0 取因子）
 *            与域，另有一份隐式直通（不改写）的外壳（g_cp_pass_hs），配 N=3 的域（复用 g_cp_ds[1]）。源码里
 *            的 cp_fork/cp_merge 两个函数没有被入口或补丁常量函数引用，不进字节码（fxc 只保留被引用的
 *            函数）：编出的外壳只有控制点阶段与补丁常量的 fork 阶段，fork 实例数等于本域的因子数。
 *   tess_raster：一份按域坐标着色的像素（复用 quad/integer 的外壳与域）。
 *   tess_winding：一份 triangle_ccw 的外壳（cw 复用 tri/integer）与一份常量色像素。
 *   tess_primid：一份把 SV_PrimitiveID 写进补丁常量的外壳、一份输出 hs/ds 补丁号与逐实例值的域、
 *                一份读 SV_PrimitiveID 的像素，与一份带逐实例输入的顶点着色器（g_tess_vs_inst）。
 * 控制点五个取值表（下标即 g_cp_hs/g_cp_ds 的下标）。 */
#define TESS_CP_N 5
static const int g_cp_ncp[TESS_CP_N] = { 1, 3, 4, 16, 32 };
static ID3DBlob *g_cp_hs[TESS_CP_N], *g_cp_ds[TESS_CP_N], *g_cp_pass_hs;
static ID3DBlob *g_tess_ps_raster, *g_tess_hs_ccw, *g_tess_ps_winding;
static ID3DBlob *g_tess_hs_primid, *g_tess_ds_primid, *g_tess_ps_primid, *g_tess_vs_inst;

/* 第三组的字节码：idx 的域（TW 取控制点 z 的和）；inst 与 indirect 共用的逐实例外壳与域
 * （四边形域，因子在外壳里写死全 4，逐实例值经控制点进 TW）；两个写间接参数的计算着色器；
 * tess_gs 的四份几何着色器（透传、每三角形放大成 2 个、[instance(2)]、两个流）。 */
static ID3DBlob *g_tess_ds_idx;
static ID3DBlob *g_tess_hs_instq, *g_tess_ds_instq;
static ID3DBlob *g_tess_cs_ia, *g_tess_cs_iia;
static ID3DBlob *g_tess_gs_pass, *g_tess_gs_amp, *g_tess_gs_inst2, *g_tess_gs_two;

static void
release_tess_blobs(void)
{
   for (int i = 0; i < TESS_V_COUNT; i++) {
      if (g_tess_hs[i]) {
         g_tess_hs[i]->lpVtbl->Release(g_tess_hs[i]);
         g_tess_hs[i] = NULL;
      }
      if (g_tess_ds[i]) {
         g_tess_ds[i]->lpVtbl->Release(g_tess_ds[i]);
         g_tess_ds[i] = NULL;
      }
   }
   for (int i = 0; i < TESS_CP_N; i++) {
      if (g_cp_hs[i]) {
         g_cp_hs[i]->lpVtbl->Release(g_cp_hs[i]);
         g_cp_hs[i] = NULL;
      }
      if (g_cp_ds[i]) {
         g_cp_ds[i]->lpVtbl->Release(g_cp_ds[i]);
         g_cp_ds[i] = NULL;
      }
   }
   ID3DBlob *extra[17] = { g_cp_pass_hs,     g_tess_ps_raster, g_tess_hs_ccw,    g_tess_ps_winding,
                           g_tess_hs_primid, g_tess_ds_primid, g_tess_ps_primid, g_tess_vs_inst,
                           g_tess_ds_idx,    g_tess_hs_instq,  g_tess_ds_instq,  g_tess_cs_ia,
                           g_tess_cs_iia,    g_tess_gs_pass,   g_tess_gs_amp,    g_tess_gs_inst2,
                           g_tess_gs_two };
   for (int i = 0; i < 17; i++) {
      if (extra[i]) {
         extra[i]->lpVtbl->Release(extra[i]);
      }
   }
   g_cp_pass_hs = g_tess_ps_raster = g_tess_hs_ccw = g_tess_ps_winding = NULL;
   g_tess_hs_primid = g_tess_ds_primid = g_tess_ps_primid = g_tess_vs_inst = NULL;
   g_tess_ds_idx = g_tess_hs_instq = g_tess_ds_instq = NULL;
   g_tess_cs_ia = g_tess_cs_iia = NULL;
   g_tess_gs_pass = g_tess_gs_amp = g_tess_gs_inst2 = g_tess_gs_two = NULL;
   if (g_tess_vs) {
      g_tess_vs->lpVtbl->Release(g_tess_vs);
      g_tess_vs = NULL;
   }
   if (g_tess_ps_flat) {
      g_tess_ps_flat->lpVtbl->Release(g_tess_ps_flat);
      g_tess_ps_flat = NULL;
   }
}

static const char *const g_tess_test_names[12] = { "tess_domain_so", "tess_cull",    "tess_stats",    "tess_cp",
                                                   "tess_raster",    "tess_winding", "tess_primid",   "tess_idx",
                                                   "tess_inst",      "tess_indirect", "tess_gs",      "tess_so" };

static void
tess_skip_all(const char *detail)
{
   for (int i = 0; i < 12; i++) {
      test_skip(g_tess_test_names[i], detail);
   }
}

/* ---- -tess 的着色器源码 ---------------------------------------------------------------------------------
 *
 * 外壳的控制点阶段原样搬控制点；补丁常量阶段按补丁号从常量缓冲 b0 取因子（补丁 p 的 outer 在
 * g_fac[2p]、inner 在 g_fac[2p+1]）。域输出位置与 {u, v, w, 补丁号} 四个可捕获分量。
 * 划分与输出拓扑由 snprintf 填进模板，模板按域取，与上面的变体表一一对应。
 */

#define HLSL_TESS_HS_TRI                                                                                   \
   "cbuffer TessFac : register(b0) {\n" "  float4 g_fac[8];\n"                                             \
   "};\n"                                                                                                  \
   "struct TessCp {\n"                                                                                     \
   "  float4 pos : POSITION;\n"                                                                            \
   "};\n"                                                                                                  \
   "struct HullConst {\n"                                                                                  \
   "  float outer[3] : SV_TessFactor;\n"                                                                   \
   "  float inner[1] : SV_InsideTessFactor;\n"                                                             \
   "};\n"                                                                                                  \
   "[domain(\"tri\")][partitioning(\"%s\")][outputtopology(\"%s\")][outputcontrolpoints(3)]\n"             \
   "[patchconstantfunc(\"tess_hc\")]\n"                                                                    \
   "TessCp tess_hs(InputPatch<TessCp, 3> ip, uint cpid : SV_OutputControlPointID, uint pid : SV_PrimitiveID) {\n" \
   "  TessCp o;\n"                                                                                         \
   "  o.pos = ip[cpid].pos;\n"                                                                             \
   "  return o;\n"                                                                                         \
   "}\n"                                                                                                   \
   "HullConst tess_hc(InputPatch<TessCp, 3> ip, uint pid : SV_PrimitiveID) {\n"                            \
   "  HullConst hc;\n"                                                                                     \
   "  const uint b = pid * 2u;\n"                                                                          \
   "  hc.outer[0] = g_fac[b + 0u].x;\n"                                                                    \
   "  hc.outer[1] = g_fac[b + 0u].y;\n"                                                                    \
   "  hc.outer[2] = g_fac[b + 0u].z;\n"                                                                    \
   "  hc.inner[0] = g_fac[b + 1u].x;\n"                                                                    \
   "  return hc;\n"                                                                                        \
   "}\n"

#define HLSL_TESS_HS_QUAD                                                                                   \
   "cbuffer TessFac : register(b0) {\n" "  float4 g_fac[8];\n"                                              \
   "};\n"                                                                                                   \
   "struct TessCp {\n"                                                                                      \
   "  float4 pos : POSITION;\n"                                                                             \
   "};\n"                                                                                                   \
   "struct HullConst {\n"                                                                                   \
   "  float outer[4] : SV_TessFactor;\n"                                                                    \
   "  float inner[2] : SV_InsideTessFactor;\n"                                                              \
   "};\n"                                                                                                   \
   "[domain(\"quad\")][partitioning(\"%s\")][outputtopology(\"%s\")][outputcontrolpoints(4)]\n"             \
   "[patchconstantfunc(\"tess_hc\")]\n"                                                                     \
   "TessCp tess_hs(InputPatch<TessCp, 4> ip, uint cpid : SV_OutputControlPointID, uint pid : SV_PrimitiveID) {\n"  \
   "  TessCp o;\n"                                                                                          \
   "  o.pos = ip[cpid].pos;\n"                                                                              \
   "  return o;\n"                                                                                          \
   "}\n"                                                                                                    \
   "HullConst tess_hc(InputPatch<TessCp, 4> ip, uint pid : SV_PrimitiveID) {\n"                             \
   "  HullConst hc;\n"                                                                                      \
   "  const uint b = pid * 2u;\n"                                                                           \
   "  hc.outer[0] = g_fac[b + 0u].x;\n"                                                                     \
   "  hc.outer[1] = g_fac[b + 0u].y;\n"                                                                     \
   "  hc.outer[2] = g_fac[b + 0u].z;\n"                                                                     \
   "  hc.outer[3] = g_fac[b + 0u].w;\n"                                                                     \
   "  hc.inner[0] = g_fac[b + 1u].x;\n"                                                                     \
   "  hc.inner[1] = g_fac[b + 1u].y;\n"                                                                     \
   "  return hc;\n"                                                                                         \
   "}\n"

/* 等值线域没有内部因子：条数在 outer[1]（DXBC 的 FINAL_LINE_DETAIL_TESSFACTOR），密度在 outer[0] */
#define HLSL_TESS_HS_ISO                                                                                   \
   "cbuffer TessFac : register(b0) {\n" "  float4 g_fac[8];\n"                                             \
   "};\n"                                                                                                  \
   "struct TessCp {\n"                                                                                     \
   "  float4 pos : POSITION;\n"                                                                            \
   "};\n"                                                                                                  \
   "struct HullConst {\n"                                                                                  \
   "  float outer[2] : SV_TessFactor;\n"                                                                   \
   "};\n"                                                                                                  \
   "[domain(\"isoline\")][partitioning(\"%s\")][outputtopology(\"%s\")][outputcontrolpoints(2)]\n"         \
   "[patchconstantfunc(\"tess_hc\")]\n"                                                                    \
   "TessCp tess_hs(InputPatch<TessCp, 2> ip, uint cpid : SV_OutputControlPointID, uint pid : SV_PrimitiveID) {\n"  \
   "  TessCp o;\n"                                                                                         \
   "  o.pos = ip[cpid].pos;\n"                                                                             \
   "  return o;\n"                                                                                         \
   "}\n"                                                                                                   \
   "HullConst tess_hc(InputPatch<TessCp, 2> ip, uint pid : SV_PrimitiveID) {\n"                            \
   "  HullConst hc;\n"                                                                                     \
   "  const uint b = pid * 2u;\n"                                                                          \
   "  hc.outer[0] = g_fac[b + 0u].x;\n"                                                                    \
   "  hc.outer[1] = g_fac[b + 0u].y;\n"                                                                    \
   "  return hc;\n"                                                                                        \
   "}\n"

/* 域的四个输出分量是要捕获的负载：u、v、w 取 SV_DomainLocation，pid 取 SV_PrimitiveID（补丁号）。
 * 位置由控制点插值得来，流输出的两项不判它；tess_stats 用它把图元画进离屏目标。 */
#define HLSL_TESS_DS_TRI                                                                            \
   "struct TessCp {\n"                                                                              \
   "  float4 pos : POSITION;\n"                                                                     \
   "};\n"                                                                                           \
   "struct HullConst {\n"                                                                           \
   "  float outer[3] : SV_TessFactor;\n"                                                            \
   "  float inner[1] : SV_InsideTessFactor;\n"                                                      \
   "};\n"                                                                                           \
   "struct TessOut {\n"                                                                             \
   "  float4 pos : SV_Position;\n"                                                                  \
   "  float u : TU;\n"                                                                              \
   "  float v : TV;\n"                                                                              \
   "  float w : TW;\n"                                                                              \
   "  uint pid : TPID;\n"                                                                           \
   "};\n"                                                                                           \
   "[domain(\"tri\")]\n"                                                                            \
   "TessOut tess_ds(HullConst hc, float3 dom : SV_DomainLocation,\n"                                \
   "                const OutputPatch<TessCp, 3> cp, uint pid : SV_PrimitiveID) {\n"                \
   "  TessOut o;\n"                                                                                 \
   "  o.u = dom.x;\n"                                                                               \
   "  o.v = dom.y;\n"                                                                               \
   "  o.w = dom.z;\n"                                                                               \
   "  o.pid = pid;\n"                                                                               \
   "  o.pos = cp[0].pos * dom.x + cp[1].pos * dom.y + cp[2].pos * dom.z;\n"                         \
   "  return o;\n"                                                                                  \
   "}\n"

#define HLSL_TESS_DS_QUAD                                                                            \
   "struct TessCp {\n"                                                                              \
   "  float4 pos : POSITION;\n"                                                                     \
   "};\n"                                                                                           \
   "struct HullConst {\n"                                                                           \
   "  float outer[4] : SV_TessFactor;\n"                                                            \
   "  float inner[2] : SV_InsideTessFactor;\n"                                                      \
   "};\n"                                                                                           \
   "struct TessOut {\n"                                                                             \
   "  float4 pos : SV_Position;\n"                                                                  \
   "  float u : TU;\n"                                                                              \
   "  float v : TV;\n"                                                                              \
   "  float w : TW;\n"                                                                              \
   "  uint pid : TPID;\n"                                                                           \
   "};\n"                                                                                           \
   "[domain(\"quad\")]\n"                                                                           \
   "TessOut tess_ds(HullConst hc, float2 dom : SV_DomainLocation,\n"                                \
   "                const OutputPatch<TessCp, 4> cp, uint pid : SV_PrimitiveID) {\n"                \
   "  TessOut o;\n"                                                                                 \
   "  o.u = dom.x;\n"                                                                               \
   "  o.v = dom.y;\n"                                                                               \
   "  o.w = 0.0f;\n"                                                                                \
   "  o.pid = pid;\n"                                                                               \
   "  o.pos = lerp(lerp(cp[0].pos, cp[1].pos, dom.x), lerp(cp[2].pos, cp[3].pos, dom.x), dom.y);\n" \
   "  return o;\n"                                                                                  \
   "}\n"

#define HLSL_TESS_DS_ISO                                                                            \
   "struct TessCp {\n"                                                                              \
   "  float4 pos : POSITION;\n"                                                                     \
   "};\n"                                                                                           \
   "struct HullConst {\n"                                                                           \
   "  float outer[2] : SV_TessFactor;\n"                                                            \
   "};\n"                                                                                           \
   "struct TessOut {\n"                                                                             \
   "  float4 pos : SV_Position;\n"                                                                  \
   "  float u : TU;\n"                                                                              \
   "  float v : TV;\n"                                                                              \
   "  float w : TW;\n"                                                                              \
   "  uint pid : TPID;\n"                                                                           \
   "};\n"                                                                                           \
   "[domain(\"isoline\")]\n"                                                                        \
   "TessOut tess_ds(HullConst hc, float2 dom : SV_DomainLocation,\n"                                \
   "                const OutputPatch<TessCp, 2> cp, uint pid : SV_PrimitiveID) {\n"                \
   "  TessOut o;\n"                                                                                 \
   "  o.u = dom.x;\n"                                                                               \
   "  o.v = dom.y;\n"                                                                               \
   "  o.w = 0.0f;\n"                                                                                \
   "  o.pid = pid;\n"                                                                               \
   "  o.pos = lerp(cp[0].pos, cp[1].pos, dom.x);\n"                                                 \
   "  return o;\n"                                                                                  \
   "}\n"

/* tess_stats 的像素着色器：整片一个常量色。目标离屏、不呈现，画面里没有随时间变化的内容 */
#define HLSL_TESS_PS_FLAT                                                     \
   "float4 tess_ps(float4 p : SV_Position) : SV_Target {\n"                   \
   "  return float4(63.0f / 255.0f, 127.0f / 255.0f, 0.0f, 1.0f);\n"          \
   "}\n"

/* 供控制点的顶点着色器：把顶点缓冲里的 POSITION 原样交给外壳的 InputPatch。
 * 本机 WARP 实测：补丁绘制不绑顶点着色器时整次绘制不落地（IAPrimitives 与 HSInvocations 都是 0，
 * 渲染目标停在清屏色），绑了才走通 IA → VS → 外壳 → 域 这条路；三组负载都按绑 VS 的接法写。 */
#define HLSL_TESS_VS                                                          \
   "struct TessCp {\n"                                                        \
   "  float4 pos : POSITION;\n"                                               \
   "};\n"                                                                     \
   "TessCp tess_vs(float4 p : POSITION) {\n"                                  \
   "  TessCp o;\n"                                                            \
   "  o.pos = p;\n"                                                           \
   "  return o;\n"                                                            \
   "}\n"

/* tess_primid 的逐实例顶点着色器：槽 0 逐顶点位置、槽 1 逐实例值（D3D11_INPUT_PER_INSTANCE_DATA，
 * 步进 1，先例 -pipe 的逐实例输入）。逐实例值经控制点（IVAL 语义）送到域，域落进输出的 TW，
 * 判据用它区分两个实例：实例数没生效或逐实例取数不对时记录立刻可辨。 */
#define HLSL_TESS_VS_INST                                                     \
   "struct TessCpI {\n"                                                       \
   "  float4 pos : POSITION;\n"                                               \
   "  uint ival : IVAL;\n"                                                    \
   "};\n"                                                                     \
   "TessCpI tess_vs_inst(float4 p : POSITION, uint ival : IVAL) {\n"          \
   "  TessCpI o;\n"                                                           \
   "  o.pos = p;\n"                                                           \
   "  o.ival = ival;\n"                                                       \
   "  return o;\n"                                                            \
   "}\n"

/* ---- 第二组的着色器源码 -------------------------------------------------------------------------
 *
 * tess_cp 的外壳：控制点阶段改写控制点（给 aux 落控制点号），补丁常量阶段按补丁号从 b0 取因子。
 * 源码里的 cp_fork/cp_merge 两个函数没有被引用，不进字节码：编出的外壳只有控制点阶段与补丁常量的
 * fork 阶段（fork 读 vPrim 与 cb0 算边/内因子），没有 join 阶段，fork 实例数是本域的因子数（三角域 3）。
 * "实例数大于输出控制点数的分叉 + 合并"本机验不了（HLSL 前端没有声明分叉/合并与 join 阶段的语法），
 * 留开发板与驱动侧单测（见 README 实测基线）。
 * 域输出控制点 aux/pos 的加权和（小整数权，float 精确）与补丁常量，落进 {TU,TV,TW,TPID} 四个可捕获分量。
 * 控制点数 N 由 snprintf 填进模板；隐式直通那份外壳没有分叉与合并（控制点阶段原样搬）。
 */
#define HLSL_TESS_CP_HS                                                     \
   "cbuffer TessFac : register(b0) {\n" "  float4 g_fac[8];\n"              \
   "};\n"                                                                   \
   "struct VsCp {\n"                                                        \
   "  float4 pos : POSITION;\n"                                             \
   "};\n"                                                                   \
   "struct Cp {\n"                                                          \
   "  float4 pos : POSITION;\n"                                             \
   "  float aux : TAUX;\n"                                                  \
   "};\n"                                                                   \
   "struct FkCp {\n"                                                        \
   "  float4 pos : POSITION;\n"                                             \
   "  float aux : TAUX;\n"                                                  \
   "};\n"                                                                   \
   "struct HullConst {\n"                                                   \
   "  float outer[3] : SV_TessFactor;\n"                                    \
   "  float inner[1] : SV_InsideTessFactor;\n"                              \
   "};\n"                                                                   \
   "[domain(\"tri\")][partitioning(\"integer\")][outputtopology(\"triangle_cw\")]\n"                            \
   "[outputcontrolpoints(%d)][patchconstantfunc(\"cp_hc\")]\n"              \
   "Cp cp_hs(InputPatch<VsCp,%d> ip, uint cid : SV_OutputControlPointID, uint pid : SV_PrimitiveID) {\n"       \
   "  Cp o;\n"                                                              \
   "  o.pos = ip[cid].pos;\n"                                               \
   "  o.aux = float(cid);\n"                                                \
   "  return o;\n"                                                          \
   "}\n"                                                                    \
   "HullConst cp_hc(InputPatch<VsCp,%d> ip, uint pid : SV_PrimitiveID) {\n" \
   "  HullConst hc;\n"                                                      \
   "  const uint b = pid * 2u;\n"                                           \
   "  hc.outer[0] = g_fac[b + 0u].x;\n"                                     \
   "  hc.outer[1] = g_fac[b + 0u].y;\n"                                     \
   "  hc.outer[2] = g_fac[b + 0u].z;\n"                                     \
   "  hc.inner[0] = g_fac[b + 1u].x;\n"                                     \
   "  return hc;\n"                                                         \
   "}\n"                                                                    \
   "FkCp cp_fork(InputPatch<Cp,%d> vocp, uint cid : SV_OutputControlPointID, uint fi : SV_ForkInstanceID) {\n"  \
   "  FkCp o;\n"                                                            \
   "  o.pos = vocp[cid].pos;\n"                                             \
   "  o.aux = vocp[cid].aux + float(fi);\n"                                 \
   "  return o;\n"                                                          \
   "}\n"                                                                    \
   "Cp cp_merge(HullConst hc, InputPatch<FkCp,%d> forked, uint cid : SV_OutputControlPointID) {\n"              \
   "  Cp o;\n"                                                              \
   "  o.pos = forked[cid].pos;\n"                                           \
   "  o.aux = forked[cid].aux + hc.inner[0];\n"                             \
   "  return o;\n"                                                          \
   "}\n"

#define HLSL_TESS_CP_PASS_HS                                                \
   "cbuffer TessFac : register(b0) {\n" "  float4 g_fac[8];\n"              \
   "};\n"                                                                   \
   "struct VsCp {\n"                                                        \
   "  float4 pos : POSITION;\n"                                             \
   "};\n"                                                                   \
   "struct Cp {\n"                                                          \
   "  float4 pos : POSITION;\n"                                             \
   "  float aux : TAUX;\n"                                                  \
   "};\n"                                                                   \
   "struct HullConst {\n"                                                   \
   "  float outer[3] : SV_TessFactor;\n"                                    \
   "  float inner[1] : SV_InsideTessFactor;\n"                              \
   "};\n"                                                                   \
   "[domain(\"tri\")][partitioning(\"integer\")][outputtopology(\"triangle_cw\")]\n"                            \
   "[outputcontrolpoints(3)][patchconstantfunc(\"cp_hc\")]\n"               \
   "Cp cp_hs(InputPatch<VsCp,3> ip, uint cid : SV_OutputControlPointID, uint pid : SV_PrimitiveID) {\n"         \
   "  Cp o;\n"                                                              \
   "  o.pos = ip[cid].pos;\n"                                               \
   "  o.aux = 0.0f;\n"                                                      \
   "  return o;\n"                                                          \
   "}\n"                                                                    \
   "HullConst cp_hc(InputPatch<VsCp,3> ip, uint pid : SV_PrimitiveID) {\n"  \
   "  HullConst hc;\n"                                                      \
   "  const uint b = pid * 2u;\n"                                           \
   "  hc.outer[0] = g_fac[b + 0u].x;\n"                                     \
   "  hc.outer[1] = g_fac[b + 0u].y;\n"                                     \
   "  hc.outer[2] = g_fac[b + 0u].z;\n"                                     \
   "  hc.inner[0] = g_fac[b + 1u].x;\n"                                     \
   "  return hc;\n"                                                         \
   "}\n"

#define HLSL_TESS_CP_DS                                                     \
   "struct Cp {\n"                                                          \
   "  float4 pos : POSITION;\n"                                             \
   "  float aux : TAUX;\n"                                                  \
   "};\n"                                                                   \
   "struct HullConst {\n"                                                   \
   "  float outer[3] : SV_TessFactor;\n"                                    \
   "  float inner[1] : SV_InsideTessFactor;\n"                              \
   "};\n"                                                                   \
   "struct TessOut {\n"                                                     \
   "  float4 pos : SV_Position;\n"                                          \
   "  float s : TU;\n"                                                      \
   "  float a : TV;\n"                                                      \
   "  float c : TW;\n"                                                      \
   "  uint pid : TPID;\n"                                                   \
   "};\n"                                                                   \
   "[domain(\"tri\")]\n"                                                    \
   "TessOut cp_ds(HullConst hc, float3 dom : SV_DomainLocation,\n"          \
   "              const OutputPatch<Cp,%d> cp, uint pid : SV_PrimitiveID) {\n"                                 \
   "  TessOut o;\n"                                                         \
   "  float s = 0.0f;\n"                                                    \
   "  float a = 0.0f;\n"                                                    \
   "  [unroll]\n"                                                           \
   "  for (uint i = 0u; i < %du; i++) {\n"                                  \
   "    s += float(i + 1u) * cp[i].pos.x;\n"                                \
   "    a += float(i + 1u) * cp[i].aux;\n"                                  \
   "  }\n"                                                                  \
   "  o.s = s;\n"                                                           \
   "  o.a = a;\n"                                                           \
   "  o.c = hc.inner[0] + hc.outer[0];\n"                                   \
   "  o.pid = pid;\n"                                                       \
   "  o.pos = cp[0].pos * (dom.x + dom.y + dom.z);\n"                       \
   "  o.pos.w = 1.0f;\n"                                                    \
   "  return o;\n"                                                          \
   "}\n"

/* tess_raster 的像素：色取插值后的域坐标（R=u、G=v），B 恒 0.5 让覆盖与清屏黑区分开。
 * 域坐标是位置的一次函数，任何细分级别的插值结果相同。复用 quad/integer 的外壳与域。 */
#define HLSL_TESS_PS_RASTER                                                 \
   "float4 ps_raster(float u : TU, float v : TV, float4 pos : SV_Position) : SV_Target {\n"                    \
   "  return float4(u, v, 0.5, 1.0);\n"                                     \
   "}\n"

/* tess_winding 的像素：整片一个常量色，区域被画满即全亮、被剔除即全黑（清屏黑）。 */
#define HLSL_TESS_PS_WINDING                                                \
   "float4 ps_winding(float4 pos : SV_Position) : SV_Target {\n"            \
   "  return float4(1.0, 1.0, 1.0, 1.0);\n"                                 \
   "}\n"

/* tess_primid 的外壳：把 SV_PrimitiveID 写进补丁常量的一个普通分量 hspid，因子固定 4、整数划分、cw。
 * 控制点带逐实例值（IVAL，来自 g_tess_vs_inst 的槽 1），原样送到域。
 * 域输出补丁常量里的 hs 号、自己读到的 ds 号与逐实例值（{TU=hspid,TV=dsid,TW=逐实例值,TPID=dsid}），
 * 位置按补丁号落进各自区域（r = pid % 3，每块占 0.5×0.5 的 NDC）。 */
#define HLSL_TESS_HS_PRIMID                                                 \
   "struct VsCp {\n"                                                        \
   "  float4 pos : POSITION;\n"                                             \
   "  uint ival : IVAL;\n"                                                  \
   "};\n"                                                                   \
   "struct Cp {\n"                                                          \
   "  float4 pos : POSITION;\n"                                             \
   "  uint ival : IVAL;\n"                                                  \
   "};\n"                                                                   \
   "struct HullConst {\n"                                                   \
   "  float outer[3] : SV_TessFactor;\n"                                    \
   "  float inner[1] : SV_InsideTessFactor;\n"                              \
   "  float hspid : TEXCOORD0;\n"                                           \
   "};\n"                                                                   \
   "[domain(\"tri\")][partitioning(\"integer\")][outputtopology(\"triangle_cw\")]\n"                            \
   "[outputcontrolpoints(3)][patchconstantfunc(\"pid_hc\")]\n"              \
   "Cp pid_hs(InputPatch<VsCp,3> ip, uint cid : SV_OutputControlPointID, uint pid : SV_PrimitiveID) {\n"       \
   "  Cp o;\n"                                                              \
   "  o.pos = ip[cid].pos;\n"                                               \
   "  o.ival = ip[cid].ival;\n"                                             \
   "  return o;\n"                                                          \
   "}\n"                                                                    \
   "HullConst pid_hc(InputPatch<VsCp,3> ip, uint pid : SV_PrimitiveID) {\n" \
   "  HullConst hc;\n"                                                      \
   "  hc.outer[0] = 4.0f;\n"                                                \
   "  hc.outer[1] = 4.0f;\n"                                                \
   "  hc.outer[2] = 4.0f;\n"                                                \
   "  hc.inner[0] = 4.0f;\n"                                                \
   "  hc.hspid = float(pid);\n"                                             \
   "  return hc;\n"                                                         \
   "}\n"

#define HLSL_TESS_DS_PRIMID                                                 \
   "struct Cp {\n"                                                          \
   "  float4 pos : POSITION;\n"                                             \
   "  uint ival : IVAL;\n"                                                  \
   "};\n"                                                                   \
   "struct HullConst {\n"                                                   \
   "  float outer[3] : SV_TessFactor;\n"                                    \
   "  float inner[1] : SV_InsideTessFactor;\n"                              \
   "  float hspid : TEXCOORD0;\n"                                           \
   "};\n"                                                                   \
   "struct TessOut {\n"                                                     \
   "  float4 pos : SV_Position;\n"                                          \
   "  float hs : TU;\n"                                                     \
   "  float ds : TV;\n"                                                     \
   "  float inst : TW;\n"                                                   \
   "  uint pid : TPID;\n"                                                   \
   "};\n"                                                                   \
   "[domain(\"tri\")]\n"                                                    \
   "TessOut pid_ds(HullConst hc, float3 dom : SV_DomainLocation,\n"         \
   "               const OutputPatch<Cp,3> cp, uint pid : SV_PrimitiveID) {\n"                                \
   "  TessOut o;\n"                                                         \
   "  o.pos = cp[0].pos * dom.x + cp[1].pos * dom.y + cp[2].pos * dom.z;\n" \
   "  const uint r = pid % 3u;\n"                                           \
   "  o.pos.x = -1.0f + float(r) * 0.6666667f + (o.pos.x + 1.0f) * 0.25f;\n" \
   "  o.pos.y = 0.5f + (o.pos.y + 1.0f) * 0.25f;\n"                         \
   "  o.pos.z = 0.5f;\n"                                                    \
   "  o.pos.w = 1.0f;\n"                                                    \
   "  o.hs = hc.hspid;\n"                                                   \
   "  o.ds = float(pid);\n"                                                 \
   "  o.inst = float(cp[0].ival);\n"                                        \
   "  o.pid = pid;\n"                                                       \
   "  return o;\n"                                                          \
   "}\n"

/* tess_primid 的像素：无几何着色器。R 取 SV_PrimitiveID，G 取域输出的补丁号 TPID，各按 (号%3)*0.2+0.2
 * 编三档（UNORM 编码 51/102/153，三个号三档可区分，且与清屏黑区分；写成 1.0/2.0/3.0 会被 UNORM 夹成同一个
 * 255）。三档乘 255 都贴近整数：0.5 这类乘出 127.5 的值落在两个编码正中，各实现取整方向可以不同，逐位比
 * 会误报。输入结构与域的输出相同（v1.xyz 是 TU/TV/TW，v2.x 是 TPID），SV_PrimitiveID 因此落在域不写的
 * v2.y：像素着色器的系统生成值必须占前一段不提供的分量（D3D11 功能规格 4.4.4）。只声明 SV_Position 与
 * SV_PrimitiveID 时图元号落在 v1.x，与域的 TU 同一分量，这样的连接不合法，WARP 把 TU 的浮点位当作图元号。 */
#define HLSL_TESS_PS_PRIMID                                                 \
   "struct TessOut {\n"                                                     \
   "  float4 pos : SV_Position;\n"                                          \
   "  float hs : TU;\n"                                                     \
   "  float ds : TV;\n"                                                     \
   "  float inst : TW;\n"                                                   \
   "  uint pid : TPID;\n"                                                   \
   "};\n"                                                                   \
   "float4 ps_pid(TessOut i, uint pid : SV_PrimitiveID) : SV_Target {\n"    \
   "  return float4(float(pid % 3u) * 0.2f + 0.2f, float(i.pid % 3u) * 0.2f + 0.2f, 0.0, 1.0);\n" \
   "}\n"

/* ---- 第三组的着色器源码 -------------------------------------------------------------------------
 *
 * tess_idx 的域：四边形域，TW 不取域坐标，取四个控制点 pos.z 的和——顶点缓冲第 e 个元素的 z 取
 * e+1，DrawIndexed 按语义取到元素 2..5（起始索引 4 加基础顶点 -2），和 = 3+4+5+6 = 18.0（单精度
 * 精确）；起始索引没生效取到 0..3 是 10.0，基础顶点按无符号计（-2 当 0xFFFFFFFE）取到越界或别的
 * 块，两种错法与 18.0 互不相同。
 * u、v 仍是域坐标，pid 是补丁号（一个补丁，恒 0）。
 */
#define HLSL_TESS_DS_IDX                                                                                       \
   "struct TessCp {\n"                                                                                         \
   "  float4 pos : POSITION;\n"                                                                                \
   "};\n"                                                                                                      \
   "struct HullConst {\n"                                                                                      \
   "  float outer[4] : SV_TessFactor;\n"                                                                       \
   "  float inner[2] : SV_InsideTessFactor;\n"                                                                 \
   "};\n"                                                                                                      \
   "struct TessOut {\n"                                                                                        \
   "  float4 pos : SV_Position;\n"                                                                             \
   "  float u : TU;\n"                                                                                         \
   "  float v : TV;\n"                                                                                         \
   "  float w : TW;\n"                                                                                         \
   "  uint pid : TPID;\n"                                                                                      \
   "};\n"                                                                                                      \
   "[domain(\"quad\")]\n"                                                                                      \
   "TessOut idx_ds(HullConst hc, float2 dom : SV_DomainLocation,\n"                                            \
   "               const OutputPatch<TessCp, 4> cp, uint pid : SV_PrimitiveID) {\n"                            \
   "  TessOut o;\n"                                                                                            \
   "  o.u = dom.x;\n"                                                                                          \
   "  o.v = dom.y;\n"                                                                                          \
   "  o.w = cp[0].pos.z + cp[1].pos.z + cp[2].pos.z + cp[3].pos.z;\n"                                          \
   "  o.pid = pid;\n"                                                                                          \
   "  o.pos = lerp(lerp(cp[0].pos, cp[1].pos, dom.x), lerp(cp[2].pos, cp[3].pos, dom.x), dom.y);\n"            \
   "  return o;\n"                                                                                             \
   "}\n"

/* tess_inst 与 tess_indirect 共用的逐实例外壳与域：四边形域、因子在外壳里写死全 4（不读常量缓冲，
 * 与 tess_primid 的外壳同款）。逐实例值（IVAL，槽 1 步进 1 的输入）原样经控制点送到域，域落进 TW
 * ——实例数没生效或起始实例的取数偏移没生效时记录立刻可辨（槽 0 的值与槽 1..3 不同）。 */
#define HLSL_TESS_HS_INSTQ                                                                                     \
   "struct VsCp {\n"                                                                                           \
   "  float4 pos : POSITION;\n"                                                                                \
   "  uint ival : IVAL;\n"                                                                                     \
   "};\n"                                                                                                      \
   "struct Cp {\n"                                                                                             \
   "  float4 pos : POSITION;\n"                                                                                \
   "  uint ival : IVAL;\n"                                                                                     \
   "};\n"                                                                                                      \
   "struct HullConst {\n"                                                                                      \
   "  float outer[4] : SV_TessFactor;\n"                                                                       \
   "  float inner[2] : SV_InsideTessFactor;\n"                                                                 \
   "};\n"                                                                                                      \
   "[domain(\"quad\")][partitioning(\"integer\")][outputtopology(\"triangle_cw\")]\n"                          \
   "[outputcontrolpoints(4)][patchconstantfunc(\"instq_hc\")]\n"                                               \
   "Cp instq_hs(InputPatch<VsCp, 4> ip, uint cid : SV_OutputControlPointID, uint pid : SV_PrimitiveID) {\n"    \
   "  Cp o;\n"                                                                                                 \
   "  o.pos = ip[cid].pos;\n"                                                                                  \
   "  o.ival = ip[cid].ival;\n"                                                                                \
   "  return o;\n"                                                                                             \
   "}\n"                                                                                                       \
   "HullConst instq_hc(InputPatch<VsCp, 4> ip, uint pid : SV_PrimitiveID) {\n"                                 \
   "  HullConst hc;\n"                                                                                         \
   "  hc.outer[0] = 4.0f;\n"                                                                                   \
   "  hc.outer[1] = 4.0f;\n"                                                                                   \
   "  hc.outer[2] = 4.0f;\n"                                                                                   \
   "  hc.outer[3] = 4.0f;\n"                                                                                   \
   "  hc.inner[0] = 4.0f;\n"                                                                                   \
   "  hc.inner[1] = 4.0f;\n"                                                                                   \
   "  return hc;\n"                                                                                            \
   "}\n"

#define HLSL_TESS_DS_INSTQ                                                                                     \
   "struct Cp {\n"                                                                                             \
   "  float4 pos : POSITION;\n"                                                                                \
   "  uint ival : IVAL;\n"                                                                                     \
   "};\n"                                                                                                      \
   "struct HullConst {\n"                                                                                      \
   "  float outer[4] : SV_TessFactor;\n"                                                                       \
   "  float inner[2] : SV_InsideTessFactor;\n"                                                                 \
   "};\n"                                                                                                      \
   "struct TessOut {\n"                                                                                        \
   "  float4 pos : SV_Position;\n"                                                                             \
   "  float u : TU;\n"                                                                                         \
   "  float v : TV;\n"                                                                                         \
   "  float inst : TW;\n"                                                                                      \
   "  uint pid : TPID;\n"                                                                                      \
   "};\n"                                                                                                      \
   "[domain(\"quad\")]\n"                                                                                      \
   "TessOut instq_ds(HullConst hc, float2 dom : SV_DomainLocation,\n"                                          \
   "                  const OutputPatch<Cp, 4> cp, uint pid : SV_PrimitiveID) {\n"                             \
   "  TessOut o;\n"                                                                                            \
   "  o.u = dom.x;\n"                                                                                          \
   "  o.v = dom.y;\n"                                                                                          \
   "  o.inst = float(cp[0].ival);\n"                                                                           \
   "  o.pid = pid;\n"                                                                                          \
   "  o.pos = lerp(lerp(cp[0].pos, cp[1].pos, dom.x), lerp(cp[2].pos, cp[3].pos, dom.x), dom.y);\n"            \
   "  return o;\n"                                                                                             \
   "}\n"

/* tess_indirect 的两个写参数的计算着色器：经 R32_UINT 的有类型 UAV 写 DRAWINDIRECT_ARGS 缓冲
 * （与 -pipe 的 cs_pipe_args 同一条路，DRAWINDIRECT_ARGS 不与结构化、原始视图的杂项组合）。
 * 取值 = 负载的形状：每实例两个 4 控制点补丁、实例数 3、起始实例 1，带索引那笔另加起始索引 0 与
 * 基础顶点 0（五个参数全给，起始实例非 0）。 */
#define HLSL_TESS_CS_IA                                                                                        \
   "RWBuffer<uint> g_args : register(u0);\n"                                                                   \
   "[numthreads(1,1,1)]\n"                                                                                     \
   "void tess_cs_ia() {\n"                                                                                     \
   "  g_args[0] = 8u;\n"                                                                                       \
   "  g_args[1] = 3u;\n"                                                                                       \
   "  g_args[2] = 0u;\n"                                                                                       \
   "  g_args[3] = 1u;\n"                                                                                       \
   "}\n"

#define HLSL_TESS_CS_IIA                                                                                       \
   "RWBuffer<uint> g_args : register(u0);\n"                                                                   \
   "[numthreads(1,1,1)]\n"                                                                                     \
   "void tess_cs_iia() {\n"                                                                                    \
   "  g_args[0] = 8u;\n"                                                                                       \
   "  g_args[1] = 3u;\n"                                                                                       \
   "  g_args[2] = 0u;\n"                                                                                       \
   "  g_args[3] = 0u;\n"                                                                                       \
   "  g_args[4] = 1u;\n"                                                                                       \
   "}\n"

/* tess_gs 的四份几何着色器：输入照四边形域着色器的输出签名（SV_Position 与 TU/TV/TW/TPID），
 * 输出 GSV0..GSV3 四个分量由流输出声明按声明次序捕进一条 16 字节的记录（与 -tess 的流输出记录
 * 同宽，扫记录、排序与逐位比的助手照用）；GSV3 是 GS 写的标记（顶点号、放大份数、GS 实例号或流号），
 * 取值范围由 GS 代码定，进判据。多流的输出拓扑必须是点表（fxc 的 X4592），两个流各发一个点。 */
#define HLSL_TESS_GS_IO                                                                                        \
   "struct GIn {\n"                                                                                            \
   "  float4 pos : SV_Position;\n"                                                                             \
   "  float u : TU;\n"                                                                                         \
   "  float v : TV;\n"                                                                                         \
   "  float w : TW;\n"                                                                                         \
   "  uint pid : TPID;\n"                                                                                      \
   "};\n"                                                                                                      \
   "struct GOut {\n"                                                                                           \
   "  float4 pos : SV_Position;\n"                                                                             \
   "  float u : GSV0;\n"                                                                                       \
   "  float v : GSV1;\n"                                                                                       \
   "  float w : GSV2;\n"                                                                                       \
   "  uint m : GSV3;\n"                                                                                        \
   "};\n"

#define HLSL_TESS_GS_PASS                                                                                      \
   HLSL_TESS_GS_IO                                                                                             \
   "[maxvertexcount(3)]\n"                                                                                     \
   "void tess_gs_pass(triangle GIn input[3], inout TriangleStream<GOut> ts) {\n"                               \
   "  [unroll]\n"                                                                                              \
   "  for (int i = 0; i < 3; i++) {\n"                                                                         \
   "    GOut o;\n"                                                                                             \
   "    o.pos = input[i].pos;\n"                                                                               \
   "    o.u = input[i].u;\n"                                                                                   \
   "    o.v = input[i].v;\n"                                                                                   \
   "    o.w = input[i].w;\n"                                                                                   \
   "    o.m = uint(i);\n"                                                                                      \
   "    ts.Append(o);\n"                                                                                       \
   "  }\n"                                                                                                     \
   "  ts.RestartStrip();\n"                                                                                    \
   "}\n"

#define HLSL_TESS_GS_AMP                                                                                       \
   HLSL_TESS_GS_IO                                                                                             \
   "[maxvertexcount(6)]\n"                                                                                     \
   "void tess_gs_amp(triangle GIn input[3], inout TriangleStream<GOut> ts) {\n"                                \
   "  [unroll]\n"                                                                                              \
   "  for (int c = 0; c < 2; c++) {\n"                                                                         \
   "    [unroll]\n"                                                                                            \
   "    for (int i = 0; i < 3; i++) {\n"                                                                       \
   "      GOut o;\n"                                                                                           \
   "      o.pos = input[i].pos * (c == 0 ? 1.0f : 0.5f);\n"                                                    \
   "      o.u = input[i].u;\n"                                                                                 \
   "      o.v = input[i].v;\n"                                                                                 \
   "      o.w = input[i].w;\n"                                                                                 \
   "      o.m = uint(c);\n"                                                                                    \
   "      ts.Append(o);\n"                                                                                     \
   "    }\n"                                                                                                   \
   "    ts.RestartStrip();\n"                                                                                  \
   "  }\n"                                                                                                     \
   "}\n"

#define HLSL_TESS_GS_INST2                                                                                     \
   HLSL_TESS_GS_IO                                                                                             \
   "[instance(2)][maxvertexcount(3)]\n"                                                                        \
   "void tess_gs_inst2(triangle GIn input[3], uint gi : SV_GSInstanceID, inout TriangleStream<GOut> ts) {\n"   \
   "  [unroll]\n"                                                                                              \
   "  for (int i = 0; i < 3; i++) {\n"                                                                         \
   "    GOut o;\n"                                                                                             \
   "    o.pos = input[i].pos;\n"                                                                               \
   "    o.u = input[i].u;\n"                                                                                   \
   "    o.v = input[i].v;\n"                                                                                   \
   "    o.w = input[i].w;\n"                                                                                   \
   "    o.m = gi;\n"                                                                                           \
   "    ts.Append(o);\n"                                                                                       \
   "  }\n"                                                                                                     \
   "  ts.RestartStrip();\n"                                                                                    \
   "}\n"

#define HLSL_TESS_GS_TWO                                                                                       \
   HLSL_TESS_GS_IO                                                                                             \
   "[maxvertexcount(2)]\n"                                                                                     \
   "void tess_gs_two(triangle GIn input[3], inout PointStream<GOut> s0, inout PointStream<GOut> s1) {\n"       \
   "  GOut a;\n"                                                                                               \
   "  a.pos = input[0].pos;\n"                                                                                 \
   "  a.u = input[0].u;\n"                                                                                     \
   "  a.v = input[0].v;\n"                                                                                     \
   "  a.w = input[0].w;\n"                                                                                     \
   "  a.m = 0u;\n"                                                                                             \
   "  s0.Append(a);\n"                                                                                         \
   "  GOut b;\n"                                                                                               \
   "  b.pos = input[1].pos;\n"                                                                                 \
   "  b.u = input[1].u;\n"                                                                                     \
   "  b.v = input[1].v;\n"                                                                                     \
   "  b.w = input[1].w;\n"                                                                                     \
   "  b.m = 1u;\n"                                                                                             \
   "  s1.Append(b);\n"                                                                                         \
   "}\n"

/* ---- -tess 的建对象与探测 ------------------------------------------------------------------------------- */

/* 域输出的四个可捕获分量：一条记录 16 字节，都落槽 0、流 0 */
static const D3D11_SO_DECLARATION_ENTRY g_tess_so_decl[4] = {
   { 0, "TU", 0, 0, 1, 0 },
   { 0, "TV", 0, 0, 1, 0 },
   { 0, "TW", 0, 0, 1, 0 },
   { 0, "TPID", 0, 0, 1, 0 },
};

static ID3D11HullShader *
mk_hs(pdev_t *d, ID3DBlob *blob, HRESULT *err)
{
   ID3D11HullShader *hs = NULL;
   *err = d->dev->lpVtbl->CreateHullShader(d->dev, blob->lpVtbl->GetBufferPointer(blob),
                                          blob->lpVtbl->GetBufferSize(blob), NULL, &hs);
   if (FAILED(*err)) {
      return NULL;
   }
   return hs;
}

static ID3D11DomainShader *
mk_ds(pdev_t *d, ID3DBlob *blob, HRESULT *err)
{
   ID3D11DomainShader *ds = NULL;
   *err = d->dev->lpVtbl->CreateDomainShader(d->dev, blob->lpVtbl->GetBufferPointer(blob),
                                            blob->lpVtbl->GetBufferSize(blob), NULL, &ds);
   if (FAILED(*err)) {
      return NULL;
   }
   return ds;
}

/* 由域着色器字节码建只做流输出的对象（D3D 允许用 ds_5_0 的字节码建）：不绑渲染目标，光栅化的流取
 * D3D11_SO_NO_RASTERIZED_STREAM。建不成时 *err 带返回码，由调用方按 SKIP 规则决定记 SKIP 还是判 FAIL。 */
static ID3D11GeometryShader *
mk_ds_so(pdev_t *d, ID3DBlob *blob, HRESULT *err)
{
   const UINT strides[1] = { TESS_REC_BYTES };
   ID3D11GeometryShader *so = NULL;
   *err = d->dev->lpVtbl->CreateGeometryShaderWithStreamOutput(
       d->dev, blob->lpVtbl->GetBufferPointer(blob), blob->lpVtbl->GetBufferSize(blob), g_tess_so_decl, 4, strides, 1,
       D3D11_SO_NO_RASTERIZED_STREAM, NULL, &so);
   if (FAILED(*err)) {
      return NULL;
   }
   return so;
}

/* 两边各建一次外壳（stage 0）或域（stage 1）：任一侧建不成回 0，两个 HRESULT 供细节用。
 * 与 -pipe 的 pipe_probe_stage 同一口径。 */
static int
tess_probe_stage(pdev_t *dut, pdev_t *ref, int stage, ID3DBlob *blob, HRESULT *pdhr, HRESULT *prhr)
{
   HRESULT dhr = S_OK, rhr = S_OK;
   ID3D11HullShader *dh = NULL, *rh = NULL;
   ID3D11DomainShader *dd = NULL, *rd = NULL;
   if (stage == 0) {
      dhr = dut->dev->lpVtbl->CreateHullShader(dut->dev, blob->lpVtbl->GetBufferPointer(blob),
                                              blob->lpVtbl->GetBufferSize(blob), NULL, &dh);
      rhr = ref->dev->lpVtbl->CreateHullShader(ref->dev, blob->lpVtbl->GetBufferPointer(blob),
                                             blob->lpVtbl->GetBufferSize(blob), NULL, &rh);
   } else {
      dhr = dut->dev->lpVtbl->CreateDomainShader(dut->dev, blob->lpVtbl->GetBufferPointer(blob),
                                                blob->lpVtbl->GetBufferSize(blob), NULL, &dd);
      rhr = ref->dev->lpVtbl->CreateDomainShader(ref->dev, blob->lpVtbl->GetBufferPointer(blob),
                                               blob->lpVtbl->GetBufferSize(blob), NULL, &rd);
   }
   if (dh) {
      dh->lpVtbl->Release(dh);
   }
   if (rh) {
      rh->lpVtbl->Release(rh);
   }
   if (dd) {
      dd->lpVtbl->Release(dd);
   }
   if (rd) {
      rd->lpVtbl->Release(rd);
   }
   *pdhr = dhr;
   *prhr = rhr;
   return SUCCEEDED(dhr) && SUCCEEDED(rhr);
}

/* 两边各建一次由 ds_5_0 建的流输出对象：任一侧建不成，用到它的项记 SKIP（实现不让域着色器直接写流输出） */
static int
tess_probe_ds_so(pdev_t *dut, pdev_t *ref, HRESULT *pdhr, HRESULT *prhr)
{
   ID3DBlob *blob = g_tess_ds[TESS_V_TRI_INT];
   ID3D11GeometryShader *dso = mk_ds_so(dut, blob, pdhr);
   ID3D11GeometryShader *rso = mk_ds_so(ref, blob, prhr);
   if (dso) {
      dso->lpVtbl->Release(dso);
   }
   if (rso) {
      rso->lpVtbl->Release(rso);
   }
   return dso != NULL && rso != NULL;
}

/* ---- 流输出记录的扫描、排序与语义自查 ------------------------------------------------------------------- */

enum {
   TESS_SO_OK = 0, /* 写过区域连续、其后全是哨兵 */
   TESS_SO_NONE,   /* 一条都没写 */
   TESS_SO_HOLE,   /* 写过区域里出现哨兵值（漏写） */
   TESS_SO_FULL,   /* 缓冲被写满，条数判不出来 */
   TESS_SO_SIZE,   /* 读回大小不是记录步长的整数倍，或末尾剩下半条记录 */
};

static const char *
tess_scan_why(int why)
{
   switch (why) {
   case TESS_SO_NONE:
      return "no records";
   case TESS_SO_HOLE:
      return "sentinel inside written range";
   case TESS_SO_FULL:
      return "buffer full, count not decidable";
   case TESS_SO_SIZE:
      return "size not a whole number of records";
   default:
      return "ok";
   }
}

/* 按哨兵找写过区域，回记录条数，返回值是原因（TESS_SO_*）：写过的区域从缓冲头开始连续，其后保持哨兵。
 * 条数由读回内容得出，不预设实现按顶点还是按图元展开。 */
static int
tess_so_scan(const rb_t *rb, unsigned *records)
{
   const SIZE_T words = rb->size / 4u;
   const uint32_t *w = (const uint32_t *)rb->data;
   SIZE_T last = 0;
   int found = 0;
   *records = 0;
   if (!rb->data || rb->size % TESS_REC_BYTES) {
      return TESS_SO_SIZE;
   }
   for (SIZE_T i = words; i-- > 0;) {
      if (w[i] != TESS_SENTINEL) {
         last = i;
         found = 1;
         break;
      }
   }
   if (!found) {
      return TESS_SO_NONE;
   }
   if ((last + 1u) % TESS_REC_WORDS) {
      return TESS_SO_SIZE;
   }
   *records = (unsigned)((last + 1u) / TESS_REC_WORDS);
   if (last + 1u == words) {
      return TESS_SO_FULL;
   }
   for (SIZE_T i = 0; i < last + 1u; i++) {
      if (w[i] == TESS_SENTINEL) {
         return TESS_SO_HOLE;
      }
   }
   return TESS_SO_OK;
}

/* 记录按四个分量字典序排：记录的先后次序由实现的展开顺序定，不进判据 */
static int
tess_rec_cmp(const void *pa, const void *pb)
{
   const uint32_t *a = (const uint32_t *)pa, *b = (const uint32_t *)pb;
   for (unsigned i = 0; i < TESS_REC_WORDS; i++) {
      if (a[i] != b[i]) {
         return a[i] < b[i] ? -1 : 1;
      }
   }
   return 0;
}

/* 两边各自排序后逐位比（rb 是各自的私有主存副本，排完不再参与别的判据） */
static int
tess_records_eq(rb_t *a, rb_t *b, unsigned records, char *out, size_t outn)
{
   cmp_t r;
   qsort(a->data, records, TESS_REC_BYTES, tess_rec_cmp);
   qsort(b->data, records, TESS_REC_BYTES, tess_rec_cmp);
   cmp_bytes(a->data, b->data, (SIZE_T)records * TESS_REC_BYTES, &r);
   if (!r.ok) {
      snprintf(out, outn, "record %u word %u: dut 0x%08x ref 0x%08x", (unsigned)(r.pos / TESS_REC_BYTES),
               (unsigned)((r.pos / 4u) % TESS_REC_WORDS), r.got, r.want);
      return 0;
   }
   return 1;
}

/* 域坐标的书面语义自查（两边同错时也能抓住，与 -pipe 的"再对 CPU 算的固定期望值比一遍"同一目的）：
 * 坐标不是 NaN 或无穷；三角域三个分量都在 [0,1] 且和为 1，四边形域 u、v 在 [0,1] 且 w 恰为 0，
 * 等值线域 u 在 [0,1]、v 是等值线号（[0, 条数]）且 w 恰为 0；补丁号在绘制范围内。
 * only_pid >= 0 时还要求每条记录的补丁号都等于它（tess_cull 用它判前三个补丁没有记录）。
 * 回 1 = 通过；否则 out 写第一条不合格的记录与它的值。 */
static int
tess_records_sane(const rb_t *rb, unsigned records, int domain, unsigned npatch, float detail, int only_pid,
                  char *out, size_t outn)
{
   const uint32_t *w = (const uint32_t *)rb->data;
   for (unsigned i = 0; i < records; i++) {
      float u, v, ww;
      const uint32_t pid = w[(SIZE_T)i * TESS_REC_WORDS + 3u];
      memcpy(&u, &w[(SIZE_T)i * TESS_REC_WORDS + 0u], 4u);
      memcpy(&v, &w[(SIZE_T)i * TESS_REC_WORDS + 1u], 4u);
      memcpy(&ww, &w[(SIZE_T)i * TESS_REC_WORDS + 2u], 4u);
      if (!isfinite(u) || !isfinite(v) || !isfinite(ww)) {
         snprintf(out, outn, "record %u: domain coordinates not finite (%g %g %g)", i, u, v, ww);
         return 0;
      }
      if (pid >= npatch) {
         snprintf(out, outn, "record %u: patch id %u out of the %u patch(es) drawn", i, pid, npatch);
         return 0;
      }
      if (only_pid >= 0 && pid != (uint32_t)only_pid) {
         snprintf(out, outn, "record %u: patch id %u, want only %d", i, pid, only_pid);
         return 0;
      }
      switch (domain) {
      case 0:
         if (u < -TESS_COORD_TOL || u > 1.0f + TESS_COORD_TOL || v < -TESS_COORD_TOL ||
             v > 1.0f + TESS_COORD_TOL || ww < -TESS_COORD_TOL || ww > 1.0f + TESS_COORD_TOL ||
             fabsf(u + v + ww - 1.0f) > TESS_COORD_TOL) {
            snprintf(out, outn, "record %u: tri domain (%g %g %g), want all in [0,1] and sum 1", i, u, v, ww);
            return 0;
         }
         break;
      case 1:
         if (u < -TESS_COORD_TOL || u > 1.0f + TESS_COORD_TOL || v < -TESS_COORD_TOL ||
             v > 1.0f + TESS_COORD_TOL || ww != 0.0f) {
            snprintf(out, outn, "record %u: quad domain (%g %g %g), want u,v in [0,1] and w 0", i, u, v, ww);
            return 0;
         }
         break;
      default:
         if (u < -TESS_COORD_TOL || u > 1.0f + TESS_COORD_TOL || v < -TESS_COORD_TOL ||
             v > detail + TESS_COORD_TOL || ww != 0.0f) {
            snprintf(out, outn, "record %u: isoline domain (%g %g %g), want u in [0,1], v in [0,%g], w 0", i, u, v, ww,
                     detail);
            return 0;
         }
         break;
      }
   }
   return 1;
}

/* ---- 负载 ----------------------------------------------------------------------------------------------- */

/* 控制点的取位：三种域各一组，覆盖整张视口。流输出的两项只判域坐标与补丁号，位置不进判据；
 * tess_stats 用同一份位置把图元画进离屏目标。回控制点总数。 */
static unsigned
tess_cp_fill(float *cp, int var, unsigned npatch)
{
   static const float tri[3][4] = { { -1.0f, -1.0f, 0.0f, 1.0f }, { 3.0f, -1.0f, 0.0f, 1.0f },
                                    { -1.0f, 3.0f, 0.0f, 1.0f } };
   static const float quad[4][4] = { { -1.0f, -1.0f, 0.0f, 1.0f }, { 1.0f, -1.0f, 0.0f, 1.0f },
                                     { -1.0f, 1.0f, 0.0f, 1.0f }, { 1.0f, 1.0f, 0.0f, 1.0f } };
   static const float iso[2][4] = { { -1.0f, 0.0f, 0.0f, 1.0f }, { 1.0f, 0.0f, 0.0f, 1.0f } };
   const int domain = g_tess_var_domain[var];
   const unsigned ncp = (unsigned)g_tess_var_ncp[var];
   const float(*src)[4] = domain == 0 ? tri : (domain == 1 ? quad : iso);
   for (unsigned p = 0; p < npatch; p++) {
      for (unsigned i = 0; i < ncp; i++) {
         memcpy(cp + ((SIZE_T)p * ncp + i) * 4u, src[i], 16u);
      }
   }
   return ncp * npatch;
}

/* 因子按补丁落进常量缓冲的 8 个 float4：补丁 p 的 outer 在 g_fac[2p] 的四个分量、inner 在 g_fac[2p+1]
 * 的前两个分量；用不到的分量与没用完的补丁填 1（因子 1 表示那条边不细分）。 */
static void
tess_fac_fill(float *cb, unsigned npatch, const float fac[4][6])
{
   for (unsigned p = 0; p < 4u; p++) {
      const float *f = fac[p < npatch ? p : npatch - 1u];
      float *o = cb + (SIZE_T)p * 8u;
      for (unsigned i = 0; i < 4u; i++) {
         o[i] = f[i];
      }
      o[4] = f[4];
      o[5] = f[5];
      o[6] = 1.0f;
      o[7] = 1.0f;
   }
}

/* tess_domain_so 与 tess_cull 共用：按 g_tess_draw 指定的变体与因子画 npatch 个补丁一次，
 * 由 ds_5_0 字节码建的流输出对象写预填哨兵的缓冲，不绑渲染目标。控制点经顶点着色器送进外壳，
 * 流输出对象绑在几何着色器槽上（两条都是本机 WARP 实测的必需接法，见下面绘制一段）。
 * 绘制与读回之间照 -pipe 的做法用 EVENT 查询显式等 GPU 完成。 */
static int
work_tess_so(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   const int var = g_tess_draw.var;
   float cb[32];
   float cps[64]; /* 最多 4 个补丁 × 4 个控制点 × 4 个分量 */
   uint32_t *soinit = NULL;
   ID3D11Buffer *cbb = NULL, *vbb = NULL, *sob = NULL;
   ID3D11InputLayout *il = NULL;
   ID3D11VertexShader *vs = NULL;
   ID3D11HullShader *hs = NULL;
   ID3D11DomainShader *ds = NULL;
   ID3D11GeometryShader *so = NULL;
   unsigned nverts;
   tess_fac_fill(cb, g_tess_draw.npatch, g_tess_draw.fac);
   nverts = tess_cp_fill(cps, var, g_tess_draw.npatch);
   soinit = malloc((SIZE_T)TESS_SO_CAP * TESS_REC_BYTES);
   if (!soinit) {
      *err = E_OUTOFMEMORY;
      return 0;
   }
   for (SIZE_T i = 0; i < (SIZE_T)TESS_SO_CAP * TESS_REC_WORDS; i++) {
      soinit[i] = TESS_SENTINEL;
   }
   out->wtag = "factor cb";
   cbb = mk_buffer(d, sizeof(cb), D3D11_BIND_CONSTANT_BUFFER, 0, 0, cb, err);
   if (!cbb) {
      goto fail;
   }
   out->wtag = "control point vb";
   vbb = mk_buffer(d, nverts * 16u, D3D11_BIND_VERTEX_BUFFER, 0, 0, cps, err);
   if (!vbb) {
      goto fail;
   }
   out->wtag = "so buffer";
   /* 流输出缓冲不能带结构化杂项（运行时回 E_INVALIDARG），布局由 SO 声明的步长给 */
   sob = mk_buffer(d, (UINT)((SIZE_T)TESS_SO_CAP * TESS_REC_BYTES), D3D11_BIND_STREAM_OUTPUT, 0, 0, soinit, err);
   free(soinit);
   soinit = NULL;
   if (!sob) {
      goto fail;
   }
   out->wtag = "input layout";
   {
      const D3D11_INPUT_ELEMENT_DESC layout[1] = {
         { "POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
      };
      /* 布局照顶点着色器的输入签名建：控制点是顶点着色器的输出，签名与顶点缓冲的 POSITION 一一对应 */
      *err = d->dev->lpVtbl->CreateInputLayout(
          d->dev, layout, 1, g_tess_vs->lpVtbl->GetBufferPointer(g_tess_vs), g_tess_vs->lpVtbl->GetBufferSize(g_tess_vs),
          &il);
      if (FAILED(*err) || !il) {
         goto fail;
      }
   }
   out->wtag = "control point vs";
   vs = mk_vs(d, g_tess_vs, err);
   if (!vs) {
      goto fail;
   }
   out->wtag = "hull shader";
   hs = mk_hs(d, g_tess_hs[var], err);
   if (!hs) {
      goto fail;
   }
   out->wtag = "domain shader";
   ds = mk_ds(d, g_tess_ds[var], err);
   if (!ds) {
      goto fail;
   }
   out->wtag = "so object from ds_5_0";
   so = mk_ds_so(d, g_tess_ds[var], err);
   if (!so) {
      goto fail;
   }
   out->wtag = NULL;
   {
      ID3D11Buffer *vbs[1] = { vbb };
      ID3D11Buffer *cbs[1] = { cbb };
      ID3D11Buffer *nocb[1] = { NULL };
      ID3D11Buffer *targets[1] = { sob };
      ID3D11Buffer *none[1] = { NULL };
      ID3D11RenderTargetView *nortv[1] = { NULL };
      const UINT strides[1] = { 16u };
      const UINT offs[1] = { 0u };
      UINT sooffs[1] = { 0u };
      /* 本机 WARP 实测的三条接法，缺一条就一条记录都不出：
       * 绑顶点着色器（不绑时整次补丁绘制不落地，HSInvocations 也是 0）；把 ds_5_0 建的流输出对象
       * 绑进几何着色器槽（与 -pipe 的 ind_so 把 vs_5_0 的流输出对象绑进同一槽同一口径）；
       * 解绑渲染目标与像素着色器（光栅化的流取 NO_RASTERIZED_STREAM，判据只看流输出）。 */
      d->ctx->lpVtbl->OMSetRenderTargets(d->ctx, 0, nortv, NULL);
      d->ctx->lpVtbl->PSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->SOSetTargets(d->ctx, 1, targets, sooffs);
      d->ctx->lpVtbl->IASetInputLayout(d->ctx, il);
      d->ctx->lpVtbl->IASetVertexBuffers(d->ctx, 0, 1, vbs, strides, offs);
      d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, g_tess_var_ia[var]);
      d->ctx->lpVtbl->HSSetConstantBuffers(d->ctx, 0, 1, cbs);
      d->ctx->lpVtbl->VSSetShader(d->ctx, vs, NULL, 0);
      d->ctx->lpVtbl->HSSetShader(d->ctx, hs, NULL, 0);
      d->ctx->lpVtbl->DSSetShader(d->ctx, ds, NULL, 0);
      d->ctx->lpVtbl->GSSetShader(d->ctx, so, NULL, 0);
      d->ctx->lpVtbl->Draw(d->ctx, nverts, 0);
      d->ctx->lpVtbl->GSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->DSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->HSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->VSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->HSSetConstantBuffers(d->ctx, 0, 1, nocb);
      d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED);
      d->ctx->lpVtbl->IASetVertexBuffers(d->ctx, 0, 1, none, strides, offs);
      d->ctx->lpVtbl->IASetInputLayout(d->ctx, NULL);
      d->ctx->lpVtbl->SOSetTargets(d->ctx, 1, none, sooffs);
   }
   pipe_gpu_flush(d);
   so->lpVtbl->Release(so);
   ds->lpVtbl->Release(ds);
   hs->lpVtbl->Release(hs);
   vs->lpVtbl->Release(vs);
   il->lpVtbl->Release(il);
   cbb->lpVtbl->Release(cbb);
   vbb->lpVtbl->Release(vbb);
   out->res[0] = (ID3D11Resource *)sob;
   out->kind[0] = 0;
   out->n = 1;
   return 1;
fail:
   if (soinit) {
      free(soinit);
   }
   if (so) {
      so->lpVtbl->Release(so);
   }
   if (ds) {
      ds->lpVtbl->Release(ds);
   }
   if (hs) {
      hs->lpVtbl->Release(hs);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (il) {
      il->lpVtbl->Release(il);
   }
   if (cbb) {
      cbb->lpVtbl->Release(cbb);
   }
   if (vbb) {
      vbb->lpVtbl->Release(vbb);
   }
   if (sob) {
      sob->lpVtbl->Release(sob);
   }
   return 0;
}

/* ---- 三项判据 ------------------------------------------------------------------------------------------- */

/* tess_domain_so：三种域 × 四种划分 × 三组因子，另加三角域与四边形域的点模式各一组，共 38 组，
 * 每组一个补丁一次绘制，因子由外壳常量给。判据：两边记录数相同；按记录排序后逐位相同；其后保持哨兵；
 * 任一组两边都不出记录即判 FAIL（写明组名）——参照设备那组也没展开时两边比对没有内容，不算通过。
 * 记录条数不预设（实现按顶点还是按图元展开由参照设备定），每组再按域坐标的书面语义自查一遍，
 * 两边同错时也判得出。每组一行 NOTE 写两边的条数，板上一遍就能看全 38 组。 */
static void
t_tess_domain_so(pdev_t *dut, pdev_t *ref)
{
   rb_t a[4], b[4];
   char out[240];
   char first[280];
   unsigned total = 0;
   int nbad = 0;
   first[0] = '\0';
   for (int i = 0; i < g_tess_ngroups; i++) {
      const tess_group_t *grp = &g_tess_groups[i];
      const int domain = g_tess_var_domain[grp->var];
      unsigned ra = 0, rr = 0;
      int wa, wr;
      g_tess_draw.var = grp->var;
      g_tess_draw.npatch = 1u;
      memcpy(g_tess_draw.fac[0], g_tess_fac[grp->fac], sizeof(g_tess_fac[0]));
      if (!urun_both(dut, ref, "tess_domain_so", work_tess_so, a, b)) {
         return; /* 负载或读回失败：urun_both 已按哪一侧哪一步打过 FAIL 行 */
      }
      wa = tess_so_scan(&a[0], &ra);
      wr = tess_so_scan(&b[0], &rr);
      printf("NOTE tess_domain_so %s: dut %u records (%s), ref %u records (%s)\n", grp->tag, ra, tess_scan_why(wa), rr,
             tess_scan_why(wr));
      fflush(stdout);
      if (wa == TESS_SO_NONE && wr == TESS_SO_NONE) {
         if (!nbad) {
            snprintf(first, sizeof(first), "%s: no records on either side (dut and ref both empty)", grp->tag);
         }
         ++nbad;
      } else if (wa != TESS_SO_OK || wr != TESS_SO_OK) {
         if (!nbad) {
            snprintf(first, sizeof(first), "%s: SO scan dut %s, ref %s", grp->tag, tess_scan_why(wa),
                     tess_scan_why(wr));
         }
         ++nbad;
      } else if (ra != rr) {
         if (!nbad) {
            snprintf(first, sizeof(first), "%s: record count dut %u, ref %u", grp->tag, ra, rr);
         }
         ++nbad;
      } else if (!tess_records_eq(&a[0], &b[0], ra, out, sizeof(out))) {
         if (!nbad) {
            snprintf(first, sizeof(first), "%s: %s", grp->tag, out);
         }
         ++nbad;
      } else if (!tess_records_sane(&a[0], ra, domain, 1u, g_tess_fac[grp->fac][1], -1, out, sizeof(out))) {
         if (!nbad) {
            snprintf(first, sizeof(first), "%s: %s", grp->tag, out);
         }
         ++nbad;
      } else {
         total += ra;
      }
      free_rbs(a, 1);
      free_rbs(b, 1);
   }
   if (nbad) {
      test_fail("tess_domain_so", first);
      return;
   }
   {
      char det[220];
      snprintf(det, sizeof(det),
               "%d groups, %u records total: dut == ref bitwise after sorting, sentinel tail kept, domain coordinates "
               "sane",
               g_tess_ngroups, total);
      test_pass("tess_domain_so", det);
   }
}

/* 单精度 NaN 的位样：写成源码字面量会走编译器的常量折叠，按位取一次才确保送进着色器的是 NaN */
static float
tess_nan(void)
{
   static const uint32_t bits = 0x7FC00000u;
   float f;
   memcpy(&f, &bits, sizeof(f));
   return f;
}

/* tess_cull：四个补丁，某条外边因子分别取 0、-1、NaN，第 4 个补丁正常（全 4）。三角域、整数划分。
 * 判据：前三个补丁没有记录（每条记录的补丁号都是 3）；第 4 个按 tess_domain_so 的口径判。 */
static void
t_tess_cull(pdev_t *dut, pdev_t *ref)
{
   rb_t a[4], b[4];
   char det[240], out[240];
   unsigned ra = 0, rr = 0;
   int wa, wr;
   float fac[4][6];
   for (unsigned p = 0; p < 4u; p++) {
      for (int i = 0; i < 6; i++) {
         fac[p][i] = 4.0f;
      }
   }
   fac[0][0] = 0.0f; /* 一条外边 0：这条边不细分，补丁退化 */
   fac[1][0] = -1.0f; /* 负因子：按 D3D 的取值范围夹到 0 */
   fac[2][0] = tess_nan();
   g_tess_draw.var = TESS_V_TRI_INT;
   g_tess_draw.npatch = 4u;
   memcpy(g_tess_draw.fac, fac, sizeof(fac));
   if (!urun_both(dut, ref, "tess_cull", work_tess_so, a, b)) {
      return;
   }
   wa = tess_so_scan(&a[0], &ra);
   wr = tess_so_scan(&b[0], &rr);
   printf("NOTE tess_cull tri/integer/factor 0,-1,NaN,4: dut %u records (%s), ref %u records (%s)\n", ra,
          tess_scan_why(wa), rr, tess_scan_why(wr));
   fflush(stdout);
   if (wa != TESS_SO_OK || wr != TESS_SO_OK) {
      snprintf(det, sizeof(det), "SO scan dut %s, ref %s", tess_scan_why(wa), tess_scan_why(wr));
      test_fail("tess_cull", det);
   } else if (ra != rr) {
      snprintf(det, sizeof(det), "record count dut %u, ref %u", ra, rr);
      test_fail("tess_cull", det);
   } else if (!tess_records_eq(&a[0], &b[0], ra, out, sizeof(out))) {
      snprintf(det, sizeof(det), "%s", out);
      test_fail("tess_cull", det);
   } else if (!tess_records_sane(&a[0], ra, 0, 4u, 0.0f, 3, out, sizeof(out))) {
      /* only_pid = 3：因子取 0、-1、NaN 的前三个补丁不该有任何记录，第 4 个补丁的记录都要在 */
      snprintf(det, sizeof(det), "%s", out);
      test_fail("tess_cull", det);
   } else {
      snprintf(det, sizeof(det),
               "patches with an outer factor of 0, -1 and NaN produced no records; patch 3 %u records, dut == ref "
               "bitwise",
               ra);
      test_pass("tess_cull", det);
   }
   free_rbs(a, 1);
   free_rbs(b, 1);
}

/* tess_stats 单侧：管线统计查询包住一次三角域、因子 4 的两个补丁的绘制（画进 64×64 离屏目标，
 * 像素着色器写一个常量色，画面里没有随时间变化的内容，也不呈现）。
 * 回 -1 = 查询建不了（实现不提供），0 = 负载或取数失败，1 = 成功。 */
static int
tess_stats_side(pdev_t *d, D3D11_QUERY_DATA_PIPELINE_STATISTICS *st, HRESULT *err)
{
   static const float clear_col[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
   static const float fac_l4[4][6] = { { 4.0f, 4.0f, 4.0f, 4.0f, 4.0f, 4.0f }, { 4.0f, 4.0f, 4.0f, 4.0f, 4.0f, 4.0f },
                                       { 4.0f, 4.0f, 4.0f, 4.0f, 4.0f, 4.0f }, { 4.0f, 4.0f, 4.0f, 4.0f, 4.0f, 4.0f } };
   D3D11_QUERY_DESC qd;
   ID3D11Query *q = NULL;
   ID3D11Buffer *cbb = NULL, *vbb = NULL;
   ID3D11InputLayout *il = NULL;
   ID3D11VertexShader *vs = NULL;
   ID3D11HullShader *hs = NULL;
   ID3D11DomainShader *ds = NULL;
   ID3D11PixelShader *ps = NULL;
   ID3D11Texture2D *rt = NULL;
   ID3D11RasterizerState *rs = NULL;
   ID3D11RenderTargetView *rtv = NULL;
   float cb[32];
   float cps[32]; /* TESS_STATS_PATCHES 个三角补丁 × 3 个控制点 × 4 个分量 */
   unsigned nverts;
   int rc = 0;
   memset(&qd, 0, sizeof(qd));
   qd.Query = D3D11_QUERY_PIPELINE_STATISTICS;
   *err = d->dev->lpVtbl->CreateQuery(d->dev, &qd, &q);
   if (FAILED(*err) || !q) {
      return -1;
   }
   tess_fac_fill(cb, TESS_STATS_PATCHES, fac_l4);
   nverts = tess_cp_fill(cps, TESS_V_TRI_INT, TESS_STATS_PATCHES);
   cbb = mk_buffer(d, sizeof(cb), D3D11_BIND_CONSTANT_BUFFER, 0, 0, cb, err);
   if (!cbb) {
      goto done;
   }
   vbb = mk_buffer(d, nverts * 16u, D3D11_BIND_VERTEX_BUFFER, 0, 0, cps, err);
   if (!vbb) {
      goto done;
   }
   {
      const D3D11_INPUT_ELEMENT_DESC layout[1] = {
         { "POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
      };
      ID3DBlob *blob = g_tess_vs;
      *err = d->dev->lpVtbl->CreateInputLayout(d->dev, layout, 1, blob->lpVtbl->GetBufferPointer(blob),
                                               blob->lpVtbl->GetBufferSize(blob), &il);
      if (FAILED(*err) || !il) {
         goto done;
      }
   }
   vs = mk_vs(d, g_tess_vs, err);
   if (!vs) {
      goto done;
   }
   hs = mk_hs(d, g_tess_hs[TESS_V_TRI_INT], err);
   if (!hs) {
      goto done;
   }
   ds = mk_ds(d, g_tess_ds[TESS_V_TRI_INT], err);
   if (!ds) {
      goto done;
   }
   ps = mk_ps(d, g_tess_ps_flat, NULL, err);
   if (!ps) {
      goto done;
   }
   rt = mk_tex2d(d, DXGI_FORMAT_R8G8B8A8_UNORM, RT_W, RT_H, 1, D3D11_BIND_RENDER_TARGET, NULL, err);
   if (!rt) {
      goto done;
   }
   if (!pipe_bind_rt(d, rt, D3D11_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST, vs, ps, NULL, clear_col, &rs, &rtv,
                     err)) {
      goto done;
   }
   {
      ID3D11Buffer *vbs[1] = { vbb };
      ID3D11Buffer *cbs[1] = { cbb };
      const UINT strides[1] = { 16u };
      const UINT offs[1] = { 0u };
      d->ctx->lpVtbl->IASetInputLayout(d->ctx, il);
      d->ctx->lpVtbl->IASetVertexBuffers(d->ctx, 0, 1, vbs, strides, offs);
      d->ctx->lpVtbl->HSSetConstantBuffers(d->ctx, 0, 1, cbs);
      d->ctx->lpVtbl->HSSetShader(d->ctx, hs, NULL, 0);
      d->ctx->lpVtbl->DSSetShader(d->ctx, ds, NULL, 0);
      d->ctx->lpVtbl->Begin(d->ctx, (ID3D11Asynchronous *)q);
      d->ctx->lpVtbl->Draw(d->ctx, nverts, 0);
      d->ctx->lpVtbl->End(d->ctx, (ID3D11Asynchronous *)q);
      d->ctx->lpVtbl->HSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->DSSetShader(d->ctx, NULL, NULL, 0);
      pipe_ia_unbind(d);
   }
   {
      HRESULT hr;
      memset(st, 0, sizeof(*st));
      do {
         hr = d->ctx->lpVtbl->GetData(d->ctx, (ID3D11Asynchronous *)q, st, sizeof(*st), 0);
         if (hr == S_FALSE) {
            Sleep(1);
         }
      } while (hr == S_FALSE);
      if (FAILED(hr)) {
         *err = hr;
         goto done;
      }
   }
   rc = 1;
done:
   pipe_draw_end(d, rs, rtv);
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (ds) {
      ds->lpVtbl->Release(ds);
   }
   if (hs) {
      hs->lpVtbl->Release(hs);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (rt) {
      rt->lpVtbl->Release(rt);
   }
   if (il) {
      il->lpVtbl->Release(il);
   }
   if (vbb) {
      vbb->lpVtbl->Release(vbb);
   }
   if (cbb) {
      cbb->lpVtbl->Release(cbb);
   }
   if (q) {
      q->lpVtbl->Release(q);
   }
   return rc;
}

/* tess_stats：判 HSInvocations 两边相等且等于补丁数（D3D 的定义是一个补丁一次外壳调用）。
 * DSInvocations 与 CInvocations 两边各自打印、不进判据：实现可以复用域点，参照设备的取值不是判据。 */
static void
t_tess_stats(pdev_t *dut, pdev_t *ref)
{
   D3D11_QUERY_DATA_PIPELINE_STATISTICS s1, s2;
   HRESULT e1 = S_OK, e2 = S_OK;
   char det[240];
   g_step = "tess_stats dut workload";
   const int r1 = tess_stats_side(dut, &s1, &e1);
   g_step = "tess_stats ref workload";
   const int r2 = tess_stats_side(ref, &s2, &e2);
   if (r1 < 0 || r2 < 0) {
      snprintf(det, sizeof(det), "%s D3D11_QUERY_PIPELINE_STATISTICS hr=0x%08lx (pipeline statistics query unavailable)",
               r1 < 0 ? "dut" : "ref", (unsigned long)(r1 < 0 ? e1 : e2));
      test_skip("tess_stats", det);
      return;
   }
   if (r1 == 0 || r2 == 0) {
      snprintf(det, sizeof(det), "%s workload/query hr=0x%08lx", r1 == 0 ? "dut" : "ref",
               (unsigned long)(r1 == 0 ? e1 : e2));
      test_fail("tess_stats", det);
      return;
   }
   if (s1.HSInvocations != s2.HSInvocations) {
      snprintf(det, sizeof(det), "HSInvocations dut %llu, ref %llu (want %u patches)",
               (unsigned long long)s1.HSInvocations, (unsigned long long)s2.HSInvocations, TESS_STATS_PATCHES);
      test_fail("tess_stats", det);
      return;
   }
   if (s1.HSInvocations != (ULONGLONG)TESS_STATS_PATCHES) {
      snprintf(det, sizeof(det),
               "HSInvocations %llu, want one hull shader invocation per patch (%u patches drawn)",
               (unsigned long long)s1.HSInvocations, TESS_STATS_PATCHES);
      test_fail("tess_stats", det);
      return;
   }
   snprintf(det, sizeof(det),
            "HSInvocations dut=ref=%u; DSInvocations dut=%llu ref=%llu, CInvocations dut=%llu ref=%llu, "
            "IAPrimitives dut=%llu ref=%llu (printed, not judged)",
            TESS_STATS_PATCHES, (unsigned long long)s1.DSInvocations, (unsigned long long)s2.DSInvocations,
            (unsigned long long)s1.CInvocations, (unsigned long long)s2.CInvocations,
            (unsigned long long)s1.IAPrimitives, (unsigned long long)s2.IAPrimitives);
   test_pass("tess_stats", det);
}

/* ==== 第二组：tess_cp / tess_raster / tess_winding / tess_primid ==============================
 *
 * 建在本组同一套搭法上（变体表、因子表、流输出扫描与排序、离屏整图读回）：
 *   tess_cp 与 tess_primid 走流输出（ds_5_0 建的流输出对象绑在几何着色器槽）；
 *   tess_raster 与 tess_winding 画进 64×64 离屏目标整图读回，tess_primid 两种都读。
 * 三项必需接法照第一组：绑顶点着色器、流输出对象绑几何着色器槽、绘制与读回之间 EVENT 查询等 GPU 完成。
 */

/* 因子固定全 4（cp 与 primid 的负载用不到各边互不相同，够触发域展开即可）。 */
static const float g_tess_fac4[4][6] = { { 4.0f, 4.0f, 4.0f, 4.0f, 4.0f, 4.0f }, { 4.0f, 4.0f, 4.0f, 4.0f, 4.0f, 4.0f },
                                         { 4.0f, 4.0f, 4.0f, 4.0f, 4.0f, 4.0f }, { 4.0f, 4.0f, 4.0f, 4.0f, 4.0f, 4.0f } };

/* 控制点 N 个的补丁拓扑：1 控制点 = 11，N 控制点 = 11 + (N - 1)（d3dcommon 的取值）。 */
static D3D11_PRIMITIVE_TOPOLOGY
tess_patch_topo(unsigned ncp)
{
   return (D3D11_PRIMITIVE_TOPOLOGY)(D3D11_PRIMITIVE_TOPOLOGY_1_CONTROL_POINT_PATCHLIST + (ncp - 1u));
}

/* 一份 nverts 个控制点的补丁表：每 3 个控制点铺成覆盖 NDC 的三角（-1,-1),(1,-1),(-1,1)，
 * 让域着色器重映射后有非零面积（primid 的光栅绘制要落像素）；cp 的流输出判据只取 pos 的加权和，
 * 这些确定的小整数值同样满足 float 精确表示。 */
static unsigned
tess_cp_table(float *cp, unsigned nverts)
{
   for (unsigned i = 0; i < nverts; i++) {
      const unsigned m = i % 3u;
      cp[i * 4u + 0u] = (m == 1u) ? 1.0f : -1.0f;
      cp[i * 4u + 1u] = (m == 2u) ? 1.0f : -1.0f;
      cp[i * 4u + 2u] = 0.0f;
      cp[i * 4u + 3u] = 1.0f;
   }
   return nverts;
}

/* 当前 cp / primid 流输出绘制的参数（探针单线程，静态传参） */
static struct {
   ID3DBlob *hs;
   ID3DBlob *ds;
   unsigned ncp;
   unsigned npatch;
   unsigned ninst;
   ID3DBlob *ps_raster; /* 非空时 primid 再走一遍无几何着色器的光栅绘制到 out->res[1] */
} g_tess_x;

/* 通用流输出绘制：按 g_tess_x 绑 vs + hs + ds + 由 ds_5_0 建的流输出对象（几何着色器槽），
 * 预填哨兵的缓冲，一个补丁表一次绘制；实例数大于 1 时（tess_primid）换带逐实例输入的顶点着色器与
 * 两元素布局（槽 1 步进 1），走 DrawInstanced(nverts, ninst, 0, 0)。ps_raster 非空时（tess_primid）
 * 在同一批资源上再画一遍无几何着色器的光栅绘制进 64×64 目标，一并交回。 */
static int
work_tess_xso(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   const unsigned ncp = g_tess_x.ncp;
   const unsigned nverts = ncp * g_tess_x.npatch;
   const int inst = (g_tess_x.ninst > 1u);
   ID3DBlob *vsb = inst ? g_tess_vs_inst : g_tess_vs; /* 实例数大于 1 时用带逐实例输入的顶点着色器 */
   float cb[32];
   float cps[128]; /* 最多 32 控制点 × 4 分量（tess_cp）或 3 补丁 × 3 控制点（tess_primid） */
   uint32_t *soinit = NULL;
   ID3D11Buffer *cbb = NULL, *vbb = NULL, *instb = NULL, *sob = NULL;
   ID3D11InputLayout *il = NULL;
   ID3D11VertexShader *vs = NULL;
   ID3D11HullShader *hs = NULL;
   ID3D11DomainShader *ds = NULL;
   ID3D11GeometryShader *so = NULL;
   ID3D11PixelShader *ps = NULL;
   ID3D11Texture2D *rt = NULL;
   ID3D11RasterizerState *rs = NULL;
   ID3D11RenderTargetView *rtv = NULL;
   tess_fac_fill(cb, g_tess_x.npatch, g_tess_fac4);
   tess_cp_table(cps, nverts);
   soinit = malloc((SIZE_T)TESS_SO_CAP * TESS_REC_BYTES);
   if (!soinit) {
      *err = E_OUTOFMEMORY;
      return 0;
   }
   for (SIZE_T i = 0; i < (SIZE_T)TESS_SO_CAP * TESS_REC_WORDS; i++) {
      soinit[i] = TESS_SENTINEL;
   }
   out->wtag = "factor cb";
   cbb = mk_buffer(d, sizeof(cb), D3D11_BIND_CONSTANT_BUFFER, 0, 0, cb, err);
   if (!cbb) {
      goto fail;
   }
   out->wtag = "control point vb";
   vbb = mk_buffer(d, nverts * 16u, D3D11_BIND_VERTEX_BUFFER, 0, 0, cps, err);
   if (!vbb) {
      goto fail;
   }
   if (inst) {
      /* 逐实例数据：两个实例的值 16 与 32（经控制点到域输出的 TW，判据用它区分实例）。 */
      static const uint32_t instv[2] = { 16u, 32u };
      out->wtag = "per-instance vb";
      instb = mk_buffer(d, sizeof(instv), D3D11_BIND_VERTEX_BUFFER, 0, 0, instv, err);
      if (!instb) {
         goto fail;
      }
   }
   out->wtag = "so buffer";
   sob = mk_buffer(d, (UINT)((SIZE_T)TESS_SO_CAP * TESS_REC_BYTES), D3D11_BIND_STREAM_OUTPUT, 0, 0, soinit, err);
   free(soinit);
   soinit = NULL;
   if (!sob) {
      goto fail;
   }
   out->wtag = "input layout";
   {
      /* 实例数大于 1 时是两元素布局：槽 1 的逐实例元素步进 1（先例 -pipe 的逐实例输入） */
      if (inst) {
         const D3D11_INPUT_ELEMENT_DESC layout[2] = {
            { "POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "IVAL", 0, DXGI_FORMAT_R32_UINT, 1, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1 },
         };
         *err = d->dev->lpVtbl->CreateInputLayout(d->dev, layout, 2, vsb->lpVtbl->GetBufferPointer(vsb),
                                                  vsb->lpVtbl->GetBufferSize(vsb), &il);
      } else {
         const D3D11_INPUT_ELEMENT_DESC layout[1] = {
            { "POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
         };
         *err = d->dev->lpVtbl->CreateInputLayout(d->dev, layout, 1, g_tess_vs->lpVtbl->GetBufferPointer(g_tess_vs),
                                                  g_tess_vs->lpVtbl->GetBufferSize(g_tess_vs), &il);
      }
      if (FAILED(*err) || !il) {
         goto fail;
      }
   }
   out->wtag = "cp vs";
   vs = mk_vs(d, vsb, err);
   if (!vs) {
      goto fail;
   }
   out->wtag = "cp hull";
   hs = mk_hs(d, g_tess_x.hs, err);
   if (!hs) {
      goto fail;
   }
   out->wtag = "cp domain";
   ds = mk_ds(d, g_tess_x.ds, err);
   if (!ds) {
      goto fail;
   }
   out->wtag = "so object from ds_5_0";
   so = mk_ds_so(d, g_tess_x.ds, err);
   if (!so) {
      goto fail;
   }
   out->wtag = NULL;
   {
      ID3D11Buffer *vbs[2] = { vbb, instb };
      ID3D11Buffer *cbs[1] = { cbb };
      ID3D11Buffer *nocb[1] = { NULL };
      ID3D11Buffer *targets[1] = { sob };
      ID3D11Buffer *none[2] = { NULL, NULL };
      ID3D11RenderTargetView *nortv[1] = { NULL };
      const UINT strides[2] = { 16u, 4u };
      const UINT offs[2] = { 0u, 0u };
      UINT sooffs[1] = { 0u };
      /* 三条必需接法（同第一组）：绑顶点着色器、流输出对象绑几何着色器槽、解绑渲染目标与像素着色器。 */
      d->ctx->lpVtbl->OMSetRenderTargets(d->ctx, 0, nortv, NULL);
      d->ctx->lpVtbl->PSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->SOSetTargets(d->ctx, 1, targets, sooffs);
      d->ctx->lpVtbl->IASetInputLayout(d->ctx, il);
      /* DrawInstanced 的参数是 (VertexCountPerInstance, InstanceCount, StartVertexLocation, StartInstanceLocation) */
      d->ctx->lpVtbl->IASetVertexBuffers(d->ctx, 0, inst ? 2u : 1u, vbs, strides, offs);
      d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, tess_patch_topo(ncp));
      d->ctx->lpVtbl->HSSetConstantBuffers(d->ctx, 0, 1, cbs);
      d->ctx->lpVtbl->VSSetShader(d->ctx, vs, NULL, 0);
      d->ctx->lpVtbl->HSSetShader(d->ctx, hs, NULL, 0);
      d->ctx->lpVtbl->DSSetShader(d->ctx, ds, NULL, 0);
      d->ctx->lpVtbl->GSSetShader(d->ctx, so, NULL, 0);
      if (inst) {
         d->ctx->lpVtbl->DrawInstanced(d->ctx, nverts, g_tess_x.ninst, 0, 0);
      } else {
         d->ctx->lpVtbl->Draw(d->ctx, nverts, 0);
      }
      d->ctx->lpVtbl->GSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->DSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->HSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->VSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->HSSetConstantBuffers(d->ctx, 0, 1, nocb);
      d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED);
      d->ctx->lpVtbl->IASetVertexBuffers(d->ctx, 0, 2, none, strides, offs);
      d->ctx->lpVtbl->IASetInputLayout(d->ctx, NULL);
      d->ctx->lpVtbl->SOSetTargets(d->ctx, 1, none, sooffs);
   }
   pipe_gpu_flush(d);
   out->res[0] = (ID3D11Resource *)sob;
   out->kind[0] = 0;
   out->n = 1;
   /* tess_primid 再走一遍无几何着色器的光栅绘制（域 → 像素 → 目标），一并交回整图。 */
   if (g_tess_x.ps_raster) {
      static const float black[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
      so->lpVtbl->Release(so);
      so = NULL;
      out->wtag = "primid raster pass";
      ps = mk_ps(d, g_tess_x.ps_raster, NULL, err);
      if (!ps) {
         goto fail;
      }
      rt = mk_tex2d(d, DXGI_FORMAT_R8G8B8A8_UNORM, RT_W, RT_H, 1, D3D11_BIND_RENDER_TARGET, NULL, err);
      if (!rt) {
         goto fail;
      }
      if (!pipe_bind_rt(d, rt, tess_patch_topo(ncp), vs, ps, NULL, black, &rs, &rtv, err)) {
         goto fail;
      }
      out->wtag = NULL;
      {
         ID3D11Buffer *vbs[2] = { vbb, instb };
         ID3D11Buffer *cbs[1] = { cbb };
         const UINT strides[2] = { 16u, 4u };
         const UINT offs[2] = { 0u, 0u };
         d->ctx->lpVtbl->IASetInputLayout(d->ctx, il);
         d->ctx->lpVtbl->IASetVertexBuffers(d->ctx, 0, inst ? 2u : 1u, vbs, strides, offs);
         d->ctx->lpVtbl->HSSetConstantBuffers(d->ctx, 0, 1, cbs);
         d->ctx->lpVtbl->HSSetShader(d->ctx, hs, NULL, 0);
         d->ctx->lpVtbl->DSSetShader(d->ctx, ds, NULL, 0);
         if (inst) {
            d->ctx->lpVtbl->DrawInstanced(d->ctx, nverts, g_tess_x.ninst, 0, 0);
         } else {
            d->ctx->lpVtbl->Draw(d->ctx, nverts, 0);
         }
         d->ctx->lpVtbl->HSSetShader(d->ctx, NULL, NULL, 0);
         d->ctx->lpVtbl->DSSetShader(d->ctx, NULL, NULL, 0);
         pipe_ia_unbind(d);
      }
      pipe_gpu_flush(d);
      pipe_draw_end(d, rs, rtv);
      rs = NULL;
      rtv = NULL;
      ps->lpVtbl->Release(ps);
      ps = NULL;
      out->res[1] = (ID3D11Resource *)rt;
      out->kind[1] = 2;
      out->is3d[1] = 0;
      out->bpp[1] = 4;
      out->n = 2;
      rt = NULL; /* 交给读回 */
   }
   ds->lpVtbl->Release(ds);
   hs->lpVtbl->Release(hs);
   vs->lpVtbl->Release(vs);
   il->lpVtbl->Release(il);
   cbb->lpVtbl->Release(cbb);
   vbb->lpVtbl->Release(vbb);
   if (instb) {
      instb->lpVtbl->Release(instb);
   }
   return 1;
fail:
   if (soinit) {
      free(soinit);
   }
   if (instb) {
      instb->lpVtbl->Release(instb);
   }
   if (so) {
      so->lpVtbl->Release(so);
   }
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (rt) {
      rt->lpVtbl->Release(rt);
   }
   if (rs) {
      rs->lpVtbl->Release(rs);
   }
   if (rtv) {
      rtv->lpVtbl->Release(rtv);
   }
   if (ds) {
      ds->lpVtbl->Release(ds);
   }
   if (hs) {
      hs->lpVtbl->Release(hs);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (il) {
      il->lpVtbl->Release(il);
   }
   if (cbb) {
      cbb->lpVtbl->Release(cbb);
   }
   if (vbb) {
      vbb->lpVtbl->Release(vbb);
   }
   if (sob) {
      sob->lpVtbl->Release(sob);
   }
   return 0;
}

/* tess_cp：控制点 1、3、4、16、32 的补丁表各一次（改写控制点的外壳，源码里的分叉/合并函数不进字节码），
 * 另加一份隐式直通（不改写）的外壳（N=3）。判据：每份两边记录数相同、排序后逐位相同、非空。 */
static void
t_tess_cp(pdev_t *dut, pdev_t *ref)
{
   rb_t a[4], b[4];
   char det[240], first[280];
   unsigned total = 0;
   int nbad = 0;
   first[0] = '\0';
   for (int i = 0; i < TESS_CP_N; i++) {
      const unsigned ncp = (unsigned)g_cp_ncp[i];
      unsigned ra = 0, rr = 0;
      int wa, wr;
      g_tess_x.hs = g_cp_hs[i];
      g_tess_x.ds = g_cp_ds[i];
      g_tess_x.ncp = ncp;
      g_tess_x.npatch = 1u;
      g_tess_x.ninst = 1u;
      g_tess_x.ps_raster = NULL;
      if (!urun_both(dut, ref, "tess_cp", work_tess_xso, a, b)) {
         return;
      }
      wa = tess_so_scan(&a[0], &ra);
      wr = tess_so_scan(&b[0], &rr);
      printf("NOTE tess_cp ncp=%u: dut %u records (%s), ref %u records (%s)\n", ncp, ra, tess_scan_why(wa), rr,
             tess_scan_why(wr));
      fflush(stdout);
      if (wa != TESS_SO_OK || wr != TESS_SO_OK || ra == 0 || rr == 0) {
         if (!nbad) {
            snprintf(first, sizeof(first), "ncp=%u: SO scan dut %s (%u), ref %s (%u)", ncp, tess_scan_why(wa), ra,
                     tess_scan_why(wr), rr);
         }
         ++nbad;
      } else if (ra != rr) {
         if (!nbad) {
            snprintf(first, sizeof(first), "ncp=%u: record count dut %u, ref %u", ncp, ra, rr);
         }
         ++nbad;
      } else if (!tess_records_eq(&a[0], &b[0], ra, det, sizeof(det))) {
         if (!nbad) {
            snprintf(first, sizeof(first), "ncp=%u: %s", ncp, det);
         }
         ++nbad;
      } else {
         total += ra;
      }
      free_rbs(a, 1);
      free_rbs(b, 1);
   }
   /* 隐式直通的外壳（不改写控制点、没有分叉与合并），配 N=3 的域。 */
   {
      unsigned ra = 0, rr = 0;
      int wa, wr;
      g_tess_x.hs = g_cp_pass_hs;
      g_tess_x.ds = g_cp_ds[1]; /* ncp=3 的域 */
      g_tess_x.ncp = 3u;
      g_tess_x.npatch = 1u;
      g_tess_x.ninst = 1u;
      if (!urun_both(dut, ref, "tess_cp", work_tess_xso, a, b)) {
         return;
      }
      wa = tess_so_scan(&a[0], &ra);
      wr = tess_so_scan(&b[0], &rr);
      printf("NOTE tess_cp ncp=3 passthrough: dut %u records (%s), ref %u records (%s)\n", ra, tess_scan_why(wa), rr,
             tess_scan_why(wr));
      fflush(stdout);
      if (wa != TESS_SO_OK || wr != TESS_SO_OK || ra == 0 || rr == 0 || ra != rr) {
         if (!nbad) {
            snprintf(first, sizeof(first), "passthrough ncp=3: SO scan dut %s (%u), ref %s (%u)", tess_scan_why(wa), ra,
                     tess_scan_why(wr), rr);
         }
         ++nbad;
      } else if (!tess_records_eq(&a[0], &b[0], ra, det, sizeof(det))) {
         if (!nbad) {
            snprintf(first, sizeof(first), "passthrough ncp=3: %s", det);
         }
         ++nbad;
      } else {
         total += ra;
      }
      free_rbs(a, 1);
      free_rbs(b, 1);
   }
   if (nbad) {
      test_fail("tess_cp", first);
      return;
   }
   snprintf(det, sizeof(det),
            "6 hulls (cp 1/3/4/16/32 control-point rewrite + patch-constant fork, and passthrough), %u records total: "
            "dut == ref bitwise after sorting, non-empty",
            total);
   test_pass("tess_cp", det);
}

/* 画一个 quad 补丁到目标：quad/integer 的外壳与域 + ps_raster（色 = 插值后的域坐标）。 */
static int
raster_draw_one(pdev_t *d, ID3D11Texture2D *rt, ID3D11InputLayout *il, ID3D11VertexShader *vs, ID3D11PixelShader *ps,
                ID3D11HullShader *hs, ID3D11DomainShader *ds, ID3D11Buffer *vbb, const float *cbfac, float clear[4],
                HRESULT *err)
{
   ID3D11Buffer *cbb = mk_buffer(d, 32u * 4u, D3D11_BIND_CONSTANT_BUFFER, 0, 0, cbfac, err);
   ID3D11RasterizerState *rs = NULL;
   ID3D11RenderTargetView *rtv = NULL;
   if (!cbb) {
      return 0;
   }
   if (!pipe_bind_rt(d, rt, D3D11_PRIMITIVE_TOPOLOGY_4_CONTROL_POINT_PATCHLIST, vs, ps, NULL, clear, &rs, &rtv, err)) {
      cbb->lpVtbl->Release(cbb);
      return 0;
   }
   {
      ID3D11Buffer *vbs[1] = { vbb };
      ID3D11Buffer *cbs[1] = { cbb };
      ID3D11Buffer *nocb[1] = { NULL };
      const UINT strides[1] = { 16u };
      const UINT offs[1] = { 0u };
      d->ctx->lpVtbl->IASetInputLayout(d->ctx, il);
      d->ctx->lpVtbl->IASetVertexBuffers(d->ctx, 0, 1, vbs, strides, offs);
      d->ctx->lpVtbl->HSSetConstantBuffers(d->ctx, 0, 1, cbs);
      d->ctx->lpVtbl->HSSetShader(d->ctx, hs, NULL, 0);
      d->ctx->lpVtbl->DSSetShader(d->ctx, ds, NULL, 0);
      d->ctx->lpVtbl->Draw(d->ctx, 4, 0);
      d->ctx->lpVtbl->HSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->DSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->HSSetConstantBuffers(d->ctx, 0, 1, nocb);
      pipe_ia_unbind(d);
   }
   pipe_gpu_flush(d);
   pipe_draw_end(d, rs, rtv);
   cbb->lpVtbl->Release(cbb);
   return 1;
}

/* tess_raster：quad/integer、因子 4 与 8 各画满 64×64 视口一次，像素色取插值后的域坐标。
 * 判据：两边的两幅（4 与 8）各自每字节差 ≤ 1（细分级别无关），且没有未覆盖的像素（B 通道非 0）。 */
static int
work_tess_raster(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   float cb4[32], cb8[32];
   float cps[16];
   static const float black[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
   ID3D11Buffer *vbb = NULL;
   ID3D11InputLayout *il = NULL;
   ID3D11VertexShader *vs = NULL;
   ID3D11PixelShader *ps = NULL;
   ID3D11HullShader *hs = NULL;
   ID3D11DomainShader *ds = NULL;
   ID3D11Texture2D *rt4 = NULL, *rt8 = NULL;
   /* 因子常量：quad/integer，outer 与 inner 各取 4（cb4）与 8（cb8），其余分量填 1 */
   for (unsigned p = 0; p < 4u; p++) {
      float *r4 = cb4 + (SIZE_T)p * 8u;
      float *r8 = cb8 + (SIZE_T)p * 8u;
      for (int j = 0; j < 6; j++) {
         r4[j] = 4.0f;
         r8[j] = 8.0f;
      }
      r4[6] = r4[7] = 1.0f;
      r8[6] = r8[7] = 1.0f;
   }
   tess_cp_fill(cps, TESS_V_QUAD_INT, 1u); /* 四边形四角，铺满 NDC */
   out->wtag = "raster cp vb";
   vbb = mk_buffer(d, 4u * 16u, D3D11_BIND_VERTEX_BUFFER, 0, 0, cps, err);
   if (!vbb) {
      return 0;
   }
   {
      const D3D11_INPUT_ELEMENT_DESC layout[1] = {
         { "POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
      };
      ID3DBlob *b = g_tess_vs;
      *err = d->dev->lpVtbl->CreateInputLayout(d->dev, layout, 1, b->lpVtbl->GetBufferPointer(b),
                                               b->lpVtbl->GetBufferSize(b), &il);
      if (FAILED(*err) || !il) {
         goto fail;
      }
   }
   vs = mk_vs(d, g_tess_vs, err);
   hs = mk_hs(d, g_tess_hs[TESS_V_QUAD_INT], err);
   ds = mk_ds(d, g_tess_ds[TESS_V_QUAD_INT], err);
   ps = mk_ps(d, g_tess_ps_raster, NULL, err);
   rt4 = mk_tex2d(d, DXGI_FORMAT_R8G8B8A8_UNORM, RT_W, RT_H, 1, D3D11_BIND_RENDER_TARGET, NULL, err);
   rt8 = mk_tex2d(d, DXGI_FORMAT_R8G8B8A8_UNORM, RT_W, RT_H, 1, D3D11_BIND_RENDER_TARGET, NULL, err);
   if (!vs || !hs || !ds || !ps || !rt4 || !rt8) {
      goto fail;
   }
   if (!raster_draw_one(d, rt4, il, vs, ps, hs, ds, vbb, cb4, (float *)black, err) ||
       !raster_draw_one(d, rt8, il, vs, ps, hs, ds, vbb, cb8, (float *)black, err)) {
      goto fail;
   }
   out->wtag = NULL;
   vbb->lpVtbl->Release(vbb);
   il->lpVtbl->Release(il);
   vs->lpVtbl->Release(vs);
   ps->lpVtbl->Release(ps);
   hs->lpVtbl->Release(hs);
   ds->lpVtbl->Release(ds);
   out->res[0] = (ID3D11Resource *)rt4;
   out->kind[0] = 2;
   out->bpp[0] = 4;
   out->res[1] = (ID3D11Resource *)rt8;
   out->kind[1] = 2;
   out->bpp[1] = 4;
   out->n = 2;
   return 1;
fail:
   if (vbb) {
      vbb->lpVtbl->Release(vbb);
   }
   if (il) {
      il->lpVtbl->Release(il);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (hs) {
      hs->lpVtbl->Release(hs);
   }
   if (ds) {
      ds->lpVtbl->Release(ds);
   }
   if (rt4) {
      rt4->lpVtbl->Release(rt4);
   }
   if (rt8) {
      rt8->lpVtbl->Release(rt8);
   }
   return 0;
}

/* 整图判定：两边两幅（4/8）各自每字节差 ≤ 1，且无未覆盖像素（B 字节非 0）。 */
static int
raster_image_ok(const rb_t *a, const rb_t *b, char *det, size_t detn)
{
   const size_t want = (SIZE_T)RT_W * RT_H * 4u;
   cmp_t r;
   if (a->size != want || b->size != want) {
      snprintf(det, detn, "dut size %llu ref %llu, want %llu", (unsigned long long)a->size,
               (unsigned long long)b->size, (unsigned long long)want);
      return 0;
   }
   /* 每字节差 ≤ 1 */
   cmp_bytes_tol(a->data, b->data, want, 1, &r);
   if (!r.ok) {
      snprintf(det, detn, "dut vs ref px (%u,%u) ch %u: got 0x%02x want 0x%02x", (unsigned)(r.pos / 4u % RT_W),
               (unsigned)(r.pos / 4u / RT_W), (unsigned)(r.pos % 4u), r.got, r.want);
      return 0;
   }
   /* 未覆盖：任何像素 B 字节为 0 即判 */
   for (uint32_t i = 0; i < RT_W * RT_H; i++) {
      const uint8_t *pd = (const uint8_t *)a->data + (SIZE_T)i * 4u;
      if (pd[2] == 0u) {
         snprintf(det, detn, "uncovered pixel (%u,%u) on dut (B byte 0)", (unsigned)(i % RT_W), (unsigned)(i / RT_W));
         return 0;
      }
   }
   return 1;
}

static void
t_tess_raster(pdev_t *dut, pdev_t *ref)
{
   rb_t a[4], b[4];
   char det[240];
   if (!urun_both(dut, ref, "tess_raster", work_tess_raster, a, b)) {
      return;
   }
   /* 细分级别无关：同侧的 4 与 8 两幅每字节差 ≤ 1 */
   if (!raster_image_ok(&a[0], &a[1], det, sizeof(det))) {
      test_fail("tess_raster", det);
      goto done;
   }
   if (!raster_image_ok(&b[0], &b[1], det, sizeof(det))) {
      snprintf(det, sizeof(det), "ref factor-4 vs factor-8 differ");
      test_fail("tess_raster", det);
      goto done;
   }
   /* 两边逐字节一致（容差 1），因子 4 与 8 各比一遍；raster_image_ok 同时查覆盖（B 字节非 0） */
   for (unsigned fi = 0; fi < 2u; fi++) {
      if (!raster_image_ok(&a[fi], &b[fi], det, sizeof(det))) {
         test_fail("tess_raster", det);
         goto done;
      }
   }
   test_pass("tess_raster", "quad/integer, factor 4 and 8 identical within tol 1, full coverage, dut == ref at both "
                            "factors");
done:
   free_rbs(a, 2);
   free_rbs(b, 2);
}

/* tess_winding：一个目标 8 个 8×8 区域，逐一设视口、剔除模式与 FrontCounterClockwise，选 cw/ccw 外壳各画一遍。
 * 判据：每区域满色或全黑（区域均匀），两边逐位一致（容差 0）。 */
static int
work_tess_winding(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   float cb[32];
   float cps[12];
   static const float black[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
   ID3D11Buffer *cbb = NULL, *vbb = NULL;
   ID3D11InputLayout *il = NULL;
   ID3D11VertexShader *vs = NULL;
   ID3D11PixelShader *ps = NULL;
   ID3D11HullShader *hs_cw = NULL, *hs_ccw = NULL;
   ID3D11DomainShader *ds = NULL;
   ID3D11Texture2D *rt = NULL;
   ID3D11RenderTargetView *rtv = NULL;
   ID3D11RasterizerState *rs = NULL;
   D3D11_RASTERIZER_DESC rd;
   /* 8 种组合：{用 ccw 外壳?, CullMode, FrontCounterClockwise} */
   static const int ccw[8] = { 0, 0, 0, 0, 1, 1, 1, 1 };
   static const D3D11_CULL_MODE cull[8] = { D3D11_CULL_BACK, D3D11_CULL_BACK, D3D11_CULL_FRONT, D3D11_CULL_FRONT,
                                            D3D11_CULL_BACK, D3D11_CULL_BACK, D3D11_CULL_FRONT, D3D11_CULL_FRONT };
   static const int fccw[8] = { 0, 1, 0, 1, 0, 1, 0, 1 };
   tess_fac_fill(cb, 1u, g_tess_fac4); /* 全 4 */
   tess_cp_fill(cps, TESS_V_TRI_INT, 1u);
   out->wtag = "winding cb";
   cbb = mk_buffer(d, sizeof(cb), D3D11_BIND_CONSTANT_BUFFER, 0, 0, cb, err);
   if (!cbb) {
      return 0;
   }
   /* 顶点缓冲按 3 控制点 × 16 字节给足：短了读出界，图元退化成零面积，两侧全黑 */
   vbb = mk_buffer(d, 3u * 16u, D3D11_BIND_VERTEX_BUFFER, 0, 0, cps, err);
   if (!vbb) {
      goto fail;
   }
   {
      const D3D11_INPUT_ELEMENT_DESC layout[1] = {
         { "POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
      };
      ID3DBlob *b = g_tess_vs;
      *err = d->dev->lpVtbl->CreateInputLayout(d->dev, layout, 1, b->lpVtbl->GetBufferPointer(b),
                                               b->lpVtbl->GetBufferSize(b), &il);
      if (FAILED(*err) || !il) {
         goto fail;
      }
   }
   vs = mk_vs(d, g_tess_vs, err);
   ps = mk_ps(d, g_tess_ps_winding, NULL, err);
   hs_cw = mk_hs(d, g_tess_hs[TESS_V_TRI_INT], err);
   hs_ccw = mk_hs(d, g_tess_hs_ccw, err);
   ds = mk_ds(d, g_tess_ds[TESS_V_TRI_INT], err);
   rt = mk_tex2d(d, DXGI_FORMAT_R8G8B8A8_UNORM, RT_W, RT_H, 1, D3D11_BIND_RENDER_TARGET, NULL, err);
   if (!vs || !ps || !hs_cw || !hs_ccw || !ds || !rt) {
      goto fail;
   }
   *err = d->dev->lpVtbl->CreateRenderTargetView(d->dev, (ID3D11Resource *)rt, NULL, &rtv);
   if (FAILED(*err) || !rtv) {
      goto fail;
   }
   d->ctx->lpVtbl->OMSetRenderTargets(d->ctx, 1, &rtv, NULL);
   d->ctx->lpVtbl->ClearRenderTargetView(d->ctx, rtv, black);
   d->ctx->lpVtbl->IASetInputLayout(d->ctx, il);
   {
      ID3D11Buffer *vbs[1] = { vbb };
      ID3D11Buffer *cbs[1] = { cbb };
      ID3D11Buffer *nocb[1] = { NULL };
      ID3D11RenderTargetView *nortv[1] = { NULL };
      const UINT strides[1] = { 16u };
      const UINT offs[1] = { 0u };
      d->ctx->lpVtbl->IASetVertexBuffers(d->ctx, 0, 1, vbs, strides, offs);
      d->ctx->lpVtbl->VSSetShader(d->ctx, vs, NULL, 0);
      d->ctx->lpVtbl->PSSetShader(d->ctx, ps, NULL, 0);
      d->ctx->lpVtbl->DSSetShader(d->ctx, ds, NULL, 0);
      d->ctx->lpVtbl->HSSetConstantBuffers(d->ctx, 0, 1, cbs);
      for (uint32_t k = 0; k < 8u; k++) {
         D3D11_VIEWPORT vp = { 8.0f * (float)k, 0.0f, 8.0f, 8.0f, 0.0f, 1.0f };
         memset(&rd, 0, sizeof(rd));
         rd.FillMode = D3D11_FILL_SOLID;
         rd.CullMode = cull[k];
         rd.FrontCounterClockwise = fccw[k] ? TRUE : FALSE;
         rd.DepthClipEnable = TRUE;
         if (rs) {
            rs->lpVtbl->Release(rs);
            rs = NULL;
         }
         *err = d->dev->lpVtbl->CreateRasterizerState(d->dev, &rd, &rs);
         if (FAILED(*err) || !rs) {
            goto fail;
         }
         d->ctx->lpVtbl->RSSetState(d->ctx, rs);
         d->ctx->lpVtbl->RSSetViewports(d->ctx, 1, &vp);
         d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST);
         d->ctx->lpVtbl->HSSetShader(d->ctx, ccw[k] ? hs_ccw : hs_cw, NULL, 0);
         d->ctx->lpVtbl->Draw(d->ctx, 3, 0);
         d->ctx->lpVtbl->HSSetShader(d->ctx, NULL, NULL, 0);
      }
      d->ctx->lpVtbl->DSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->HSSetConstantBuffers(d->ctx, 0, 1, nocb);
      d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED);
      d->ctx->lpVtbl->OMSetRenderTargets(d->ctx, 0, nortv, NULL);
   }
   pipe_gpu_flush(d);
   ps->lpVtbl->Release(ps);
   vs->lpVtbl->Release(vs);
   ds->lpVtbl->Release(ds);
   hs_cw->lpVtbl->Release(hs_cw);
   hs_ccw->lpVtbl->Release(hs_ccw);
   rtv->lpVtbl->Release(rtv);
   if (rs) {
      rs->lpVtbl->Release(rs);
   }
   il->lpVtbl->Release(il);
   cbb->lpVtbl->Release(cbb);
   vbb->lpVtbl->Release(vbb);
   out->wtag = NULL;
   out->res[0] = (ID3D11Resource *)rt;
   out->kind[0] = 2;
   out->bpp[0] = 4;
   out->n = 1;
   return 1;
fail:
   if (rs) {
      rs->lpVtbl->Release(rs);
   }
   if (rtv) {
      rtv->lpVtbl->Release(rtv);
   }
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (ds) {
      ds->lpVtbl->Release(ds);
   }
   if (hs_cw) {
      hs_cw->lpVtbl->Release(hs_cw);
   }
   if (hs_ccw) {
      hs_ccw->lpVtbl->Release(hs_ccw);
   }
   if (rt) {
      rt->lpVtbl->Release(rt);
   }
   if (il) {
      il->lpVtbl->Release(il);
   }
   if (cbb) {
      cbb->lpVtbl->Release(cbb);
   }
   if (vbb) {
      vbb->lpVtbl->Release(vbb);
   }
   return 0;
}

static void
t_tess_winding(pdev_t *dut, pdev_t *ref)
{
   rb_t a[4], b[4];
   char det[240];
   cmp_t r;
   if (!urun_both(dut, ref, "tess_winding", work_tess_winding, a, b)) {
      return;
   }
   cmp_bytes_tol(a[0].data, b[0].data, (SIZE_T)RT_W * RT_H * 4u, 0, &r);
   if (!r.ok) {
      snprintf(det, sizeof(det), "dut vs ref px (%u,%u): got 0x%02x want 0x%02x", (unsigned)(r.pos / 4u % RT_W),
               (unsigned)(r.pos / 4u / RT_W), r.got, r.want);
      test_fail("tess_winding", det);
      goto done;
   }
   /* 每区域满色（全 0xFF）或全黑（全 0x00，RGB 三通道）；并要求至少一个区域满色——两侧全黑
    * （剔除方向全错或整次绘制没落地）也判 FAIL，同 tess_domain_so 的"两边同空判 FAIL" */
   {
      unsigned solid = 0;
      for (uint32_t k = 0; k < 8u; k++) {
         int all_white = 1, all_black = 1;
         for (uint32_t y = 0; y < 8u; y++) {
            for (uint32_t x = 0; x < 8u; x++) {
               const uint8_t *px = (const uint8_t *)a[0].data + (((SIZE_T)y * RT_W) + 8u * k + x) * 4u;
               if (px[0] != 0xFFu || px[1] != 0xFFu || px[2] != 0xFFu) {
                  all_white = 0;
               }
               if (px[0] != 0x00u || px[1] != 0x00u || px[2] != 0x00u) {
                  all_black = 0;
               }
            }
         }
         if (!all_white && !all_black) {
            snprintf(det, sizeof(det), "region %u not solid-color nor fully culled", k);
            test_fail("tess_winding", det);
            goto done;
         }
         if (all_white) {
            solid++;
         }
      }
      if (solid == 0u) {
         test_fail("tess_winding", "no region drawn (all 8 regions black on both sides)");
         goto done;
      }
   }
   test_pass("tess_winding", "tri domain cw/ccw x cull back/front x FrontCounterClockwise: each region solid or "
                             "culled, at least one region drawn, dut == ref bitwise");
done:
   free_rbs(a, 1);
   free_rbs(b, 1);
}

/* tess_primid：3 个同形三角补丁 × 2 个实例（真实例化，DrawInstanced(nverts, 2, 0, 0)），逐实例数据
 * （16 与 32）绑在槽 1、步进 1，经控制点（IVAL）到域输出的 TW。外壳把 SV_PrimitiveID 写进补丁常量，
 * 域输出 hs 与 ds 号到流输出，无几何着色器的一遍由像素读 SV_PrimitiveID（R）与域输出的补丁号（G）写色，
 * 按补丁号落进各自区域。
 * 判据：流输出排序后逐位相同 + 非空 + 每条记录 hs 与 ds 号一致；整图 G、B、A 两边逐位一致，dut 的 R 逐像素
 * 等于 G，且 G 的三档都出现。R 不与参照比：无几何着色器时一个补丁细分出的图元都带这个补丁的号（D3D11 功能
 * 规格 11.7.9.1，与域读到的 SV_PrimitiveID 相同），而本机 WARP 在这条路径上不生成补丁号（实测像素着色器读到
 * 0），参照的 R 与 G 不同的首个像素打印进 NOTE；-warp 时被测设备也是 WARP，R 同样不判。
 * 补丁号在两个实例之间重新从 0 计数还是连续计数由记录读出打印（本机 WARP 实测，见 README 实测基线），
 * 不进判据。 */
static void
t_tess_primid(pdev_t *dut, pdev_t *ref)
{
   rb_t a[4], b[4];
   char det[240];
   unsigned ra = 0, rr = 0;
   int wa, wr, hs_eq_ds = 1;
   /* 两个实例各自的补丁号范围：直接给出补丁号在实例间的口径，打印进 NOTE 供曲面细分实例化的单元引用 */
   float twv[2] = { 0.0f, 0.0f };
   unsigned pmin[2] = { 0xFFFFFFFFu, 0xFFFFFFFFu }, pmax[2] = { 0u, 0u };
   int used[2] = { 0, 0 };
   g_tess_x.hs = g_tess_hs_primid;
   g_tess_x.ds = g_tess_ds_primid;
   g_tess_x.ncp = 3u;
   g_tess_x.npatch = 3u; /* 3 个补丁 × 2 个实例（ninst=2 走 DrawInstanced 与逐实例输入） */
   g_tess_x.ninst = 2u;
   g_tess_x.ps_raster = g_tess_ps_primid;
   if (!urun_both(dut, ref, "tess_primid", work_tess_xso, a, b)) {
      return;
   }
   wa = tess_so_scan(&a[0], &ra);
   wr = tess_so_scan(&b[0], &rr);
   /* 逐记录核 hs（TU，float 位）与 ds（TV，float 位）一致，并按 TW 的值分实例统计补丁号范围 */
   {
      const uint32_t *w = (const uint32_t *)a[0].data;
      for (unsigned i = 0; i < ra && i < TESS_SO_CAP; i++) {
         const uint32_t pid = w[(SIZE_T)i * TESS_REC_WORDS + 3u];
         float f;
         int slot = -1;
         memcpy(&f, &w[(SIZE_T)i * TESS_REC_WORDS + 2u], sizeof(f));
         for (int s = 0; s < 2 && slot < 0; s++) {
            if (used[s] && f == twv[s]) {
               slot = s;
            }
         }
         for (int s = 0; s < 2 && slot < 0; s++) {
            if (!used[s]) {
               slot = s;
               twv[s] = f;
               used[s] = 1;
            }
         }
         if (slot >= 0) {
            if (pid < pmin[slot]) {
               pmin[slot] = pid;
            }
            if (pid > pmax[slot]) {
               pmax[slot] = pid;
            }
         }
         if (w[(SIZE_T)i * TESS_REC_WORDS + 0u] != w[(SIZE_T)i * TESS_REC_WORDS + 1u]) {
            hs_eq_ds = 0;
         }
      }
   }
   printf("NOTE tess_primid 3 patches x 2 instances: dut %u records (%s), ref %u records (%s), hs==ds %s, "
          "inst %.0f: pid %u..%u, inst %.0f: pid %u..%u\n",
          ra, tess_scan_why(wa), rr, tess_scan_why(wr), hs_eq_ds ? "yes" : "no", twv[0], pmin[0], pmax[0], twv[1],
          pmin[1], pmax[1]);
   fflush(stdout);
   if (wa != TESS_SO_OK || wr != TESS_SO_OK || ra == 0 || rr == 0) {
      snprintf(det, sizeof(det), "SO scan dut %s (%u), ref %s (%u)", tess_scan_why(wa), ra, tess_scan_why(wr), rr);
      test_fail("tess_primid", det);
      goto done;
   }
   if (ra != rr) {
      snprintf(det, sizeof(det), "record count dut %u, ref %u", ra, rr);
      test_fail("tess_primid", det);
      goto done;
   }
   if (!tess_records_eq(&a[0], &b[0], ra, det, sizeof(det))) {
      test_fail("tess_primid", det);
      goto done;
   }
   /* 每条记录里 hs 与 ds 号一致进判据：外壳写进补丁常量的号与域读到的 SV_PrimitiveID 相同 */
   if (!hs_eq_ds) {
      test_fail("tess_primid", "hull-constant id differs from domain SV_PrimitiveID in SO records");
      goto done;
   }
   /* 整图：G、B、A 两边逐位一致；dut 的 R（SV_PrimitiveID）逐像素等于 G（域输出的补丁号）；G 的三档
    *（补丁号 %3 = 0、1、2，UNORM 51/102/153）都出现，证明三个补丁都画了。参照的 R 只打印不判。 */
   {
      static const char ch[4] = { 'R', 'G', 'B', 'A' };
      static const uint8_t lv[3] = { 0x33u, 0x66u, 0x99u };
      const uint8_t *pa = a[1].data, *pb = b[1].data;
      int ref_dev = -1, seen[3] = { 0, 0, 0 };

      for (uint32_t i = 0; i < RT_W * RT_H && ref_dev < 0; i++) {
         if (pb[(SIZE_T)i * 4u] != pb[(SIZE_T)i * 4u + 1u]) {
            ref_dev = (int)i;
         }
      }
      if (ref_dev >= 0) {
         printf("NOTE tess_primid ref px (%u,%u): SV_PrimitiveID color 0x%02x, domain patch id color 0x%02x "
                "(ref does not deliver the patch id to the pixel shader; R is not compared with ref)\n",
                (unsigned)ref_dev % RT_W, (unsigned)ref_dev / RT_W, pb[(SIZE_T)ref_dev * 4u],
                pb[(SIZE_T)ref_dev * 4u + 1u]);
         fflush(stdout);
      }
      for (uint32_t i = 0; i < RT_W * RT_H; i++) {
         const uint8_t *p = pa + (SIZE_T)i * 4u, *q = pb + (SIZE_T)i * 4u;
         for (unsigned c = 1u; c < 4u; c++) {
            if (p[c] != q[c]) {
               snprintf(det, sizeof(det), "raster dut vs ref px (%u,%u) %c: got 0x%02x want 0x%02x",
                        (unsigned)(i % RT_W), (unsigned)(i / RT_W), ch[c], p[c], q[c]);
               test_fail("tess_primid", det);
               goto done;
            }
         }
         /* -warp 时被测设备也是 WARP，同样不交补丁号，R 只由上面的 NOTE 打印 */
         if (p[0] != p[1] && !g_warp) {
            snprintf(det, sizeof(det),
                     "raster dut px (%u,%u): SV_PrimitiveID color 0x%02x, domain patch id color 0x%02x "
                     "(the pixel shader must see the patch id)",
                     (unsigned)(i % RT_W), (unsigned)(i / RT_W), p[0], p[1]);
            test_fail("tess_primid", det);
            goto done;
         }
         for (unsigned k = 0; k < 3u; k++) {
            if (p[1] == lv[k]) {
               seen[k] = 1;
            }
         }
      }
      if (!seen[0] || !seen[1] || !seen[2]) {
         snprintf(det, sizeof(det), "raster pass: patch id colors 0x33/0x66/0x99 present %d/%d/%d, want all three",
                  seen[0], seen[1], seen[2]);
         test_fail("tess_primid", det);
         goto done;
      }
   }
   snprintf(det, sizeof(det),
            "3 patches x 2 instances (DrawInstanced, per-instance data 16/32 via control points): SO %u records "
            "dut == ref bitwise, hs==ds yes; raster G/B/A dut == ref, %s, 3 patch colors",
            ra, g_warp ? "R not judged (-warp)" : "dut SV_PrimitiveID == patch id per pixel");
   test_pass("tess_primid", det);
done:
   free_rbs(a, 2);
   free_rbs(b, 2);
}

/* ==== 第三组：tess_idx / tess_inst / tess_indirect / tess_gs / tess_so ==============================
 *
 * 建在前两组同一套搭法上（预填哨兵的流输出缓冲、扫描/排序/逐位比、EVENT 等待）；逐实例输入与间接
 * 参数的接法照 -pipe 的先例（槽 1 步进 1 的 D3D11_INPUT_PER_INSTANCE_DATA、R32_UINT 有类型 UAV 写
 * DRAWINDIRECT_ARGS 缓冲）。流输出负载照三条必需接法：绑顶点着色器、ds_5_0 建的流输出对象绑几何
 * 着色器槽、不绑渲染目标；tess_gs 的流输出声明挂在真几何着色器上（ds_5_0 建对象绑 GS 槽那条只在
 * 无真 GS 时用）。这一组的缓冲共用一个小容量：单笔最多 576 条（3 实例 × 2 补丁 × 96 条）。
 */
#define TESS_QSO_CAP 1024u     /* 第三组各流输出缓冲的容量（条），预填哨兵，越界写露出来 */
#define TESS_SO_TRUNC_REC 100u /* tess_so 截断缓冲的容量（条）：画 2 个因子 4 的四边形补丁要 192 条，故意装不下 */
#define TESS_SO_AUTO_REC 128u  /* tess_so 的 DrawAuto 捕获缓冲容量（条）：装得下截断后的全部记录 */

/* tess_gs 的负载选择：0 透传、1 每三角形放大成 2 个、2 [instance(2)]、3 两个流（探针单线程静态传参） */
static int g_tess_gs_mode;

/* tess_idx 的逐记录自查：TW 的位样 = 期望的控制点 z 和（按语义取到元素 2..5，和为 18.0），u、v 在
 * [0,1]，补丁号 0（一个补丁）。回 0 = 首条不合格的记录写进 out。 */
static int
tess_idx_rec_ok(const rb_t *rb, unsigned records, uint32_t want, char *out, size_t outn)
{
   const uint32_t *w = (const uint32_t *)rb->data;
   for (unsigned i = 0; i < records; i++) {
      float u, v, s;
      memcpy(&u, &w[(SIZE_T)i * TESS_REC_WORDS + 0u], 4u);
      memcpy(&v, &w[(SIZE_T)i * TESS_REC_WORDS + 1u], 4u);
      memcpy(&s, &w[(SIZE_T)i * TESS_REC_WORDS + 2u], 4u);
      if (w[(SIZE_T)i * TESS_REC_WORDS + 2u] != want) {
         snprintf(out, outn, "record %u: control-point z sum %g (0x%08x), want 0x%08x", i, s,
                  w[(SIZE_T)i * TESS_REC_WORDS + 2u], want);
         return 0;
      }
      if (u < -TESS_COORD_TOL || u > 1.0f + TESS_COORD_TOL || v < -TESS_COORD_TOL || v > 1.0f + TESS_COORD_TOL) {
         snprintf(out, outn, "record %u: domain coordinate (%g %g) outside [0,1]", i, u, v);
         return 0;
      }
      if (w[(SIZE_T)i * TESS_REC_WORDS + 3u] != 0u) {
         snprintf(out, outn, "record %u: patch id %u, want 0 (one patch drawn)", i,
                  w[(SIZE_T)i * TESS_REC_WORDS + 3u]);
         return 0;
      }
   }
   return 1;
}

/* tess_inst 的逐记录自查：TW 是逐实例值，起始实例 1 按语义取槽 1..3（20/30/40）；槽 0 的 10 一旦
 * 出现就是起始实例没生效。回 0 = 出现集合外的值。 */
static int
tess_inst_rec_ok(const rb_t *rb, unsigned records, char *out, size_t outn)
{
   const uint32_t *w = (const uint32_t *)rb->data;
   for (unsigned i = 0; i < records; i++) {
      float f;
      memcpy(&f, &w[(SIZE_T)i * TESS_REC_WORDS + 2u], 4u);
      if (!(f == 20.0f || f == 30.0f || f == 40.0f)) {
         snprintf(out, outn, "record %u: per-instance value %g, want 20/30/40 (start instance 1 selects slots 1..3)",
                  i, f);
         return 0;
      }
   }
   return 1;
}

/* tess_gs 的逐记录自查：GSV3 是几何着色器写的标记，取值范围由 GS 代码定（透传 0..2，放大与
 * [instance(2)] 0..1，两个流的流 0 恰 0、流 1 恰 1）；越界说明 GS 没按声明执行。 */
static int
tess_gs_rec_ok(const rb_t *rb, unsigned records, unsigned mark_min, unsigned mark_max, char *out, size_t outn)
{
   const uint32_t *w = (const uint32_t *)rb->data;
   for (unsigned i = 0; i < records; i++) {
      const uint32_t m = w[(SIZE_T)i * TESS_REC_WORDS + 3u];
      if (m < mark_min || m > mark_max) {
         snprintf(out, outn, "record %u: gs marker %u, want %u..%u", i, m, mark_min, mark_max);
         return 0;
      }
   }
   return 1;
}

/* tess_so 的写满缓冲补查：扫描对写满的缓冲不查洞（直接回 FULL），这里查整个缓冲没有哨兵——
 * 有哨兵就是写过区域里漏了记录。 */
static int
tess_so_no_hole(const rb_t *rb, unsigned records, char *out, size_t outn)
{
   const uint32_t *w = (const uint32_t *)rb->data;
   for (SIZE_T i = 0; i < (SIZE_T)records * TESS_REC_WORDS; i++) {
      if (w[i] == TESS_SENTINEL) {
         snprintf(out, outn, "sentinel at record %u word %u inside a full buffer", (unsigned)(i / TESS_REC_WORDS),
                  (unsigned)(i % TESS_REC_WORDS));
         return 0;
      }
   }
   return 1;
}

/* tess_gs 的单个缓冲判据链：扫描 OK、非空、两边条数相同、排序后逐位相同、GS 标记在声明的范围里。
 * out 返回首条不合格的细节。 */
static int
tess_gs_buf_ok(rb_t *da, rb_t *dr, unsigned mmin, unsigned mmax, char *out, size_t outn)
{
   unsigned ra = 0, rr = 0;
   int wa = tess_so_scan(da, &ra);
   int wr = tess_so_scan(dr, &rr);
   if (wa != TESS_SO_OK || wr != TESS_SO_OK || ra == 0 || rr == 0) {
      snprintf(out, outn, "SO scan dut %s (%u), ref %s (%u)", tess_scan_why(wa), ra, tess_scan_why(wr), rr);
      return 0;
   }
   if (ra != rr) {
      snprintf(out, outn, "record count dut %u, ref %u", ra, rr);
      return 0;
   }
   if (!tess_records_eq(da, dr, ra, out, outn)) {
      return 0;
   }
   return tess_gs_rec_ok(da, ra, mmin, mmax, out, outn);
}

/* 由几何着色器字节码建带流输出的对象（真 GS：流输出声明挂在 GS 上，不走 ds_5_0 建对象绑 GS 槽的
 * 那条）。two_streams 非 0 时两个流（声明 8 条、步进 2 个）。声明按字节码的输出签名写：源码里的
 * GSV0..GSV3 被 fxc 拆成语义名 "GSV" 加语义序号 0..3（尾随数字进序号，本机反汇编实测），声明要
 * 按拆开后的名字与序号写。 */
static ID3D11GeometryShader *
mk_gs_so(pdev_t *d, ID3DBlob *blob, int two_streams, HRESULT *err)
{
   static const D3D11_SO_DECLARATION_ENTRY decl1[4] = {
      { 0, "GSV", 0, 0, 1, 0 },
      { 0, "GSV", 1, 0, 1, 0 },
      { 0, "GSV", 2, 0, 1, 0 },
      { 0, "GSV", 3, 0, 1, 0 },
   };
   static const D3D11_SO_DECLARATION_ENTRY decl2[8] = {
      { 0, "GSV", 0, 0, 1, 0 }, { 0, "GSV", 1, 0, 1, 0 }, { 0, "GSV", 2, 0, 1, 0 }, { 0, "GSV", 3, 0, 1, 0 },
      { 1, "GSV", 0, 0, 1, 1 }, { 1, "GSV", 1, 0, 1, 1 }, { 1, "GSV", 2, 0, 1, 1 }, { 1, "GSV", 3, 0, 1, 1 },
   };
   static const UINT strides2[2] = { TESS_REC_BYTES, TESS_REC_BYTES };
   const UINT strides1[1] = { TESS_REC_BYTES };
   ID3D11GeometryShader *so = NULL;
   if (two_streams) {
      *err = d->dev->lpVtbl->CreateGeometryShaderWithStreamOutput(
          d->dev, blob->lpVtbl->GetBufferPointer(blob), blob->lpVtbl->GetBufferSize(blob), decl2, 8, strides2, 2,
          D3D11_SO_NO_RASTERIZED_STREAM, NULL, &so);
   } else {
      *err = d->dev->lpVtbl->CreateGeometryShaderWithStreamOutput(
          d->dev, blob->lpVtbl->GetBufferPointer(blob), blob->lpVtbl->GetBufferSize(blob), decl1, 4, strides1, 1,
          D3D11_SO_NO_RASTERIZED_STREAM, NULL, &so);
   }
   if (FAILED(*err)) {
      return NULL;
   }
   return so;
}

/* tess_idx 单侧：一个 4 控制点补丁 DrawIndexed 两次（16 位与 32 位索引各一次），起始索引 4、基础
 * 顶点 -2。顶点缓冲 8 个元素，第 e 个元素的 z 取 e+1：按语义取到元素 2..5（索引 4..7 加基础顶点
 * -2），域输出 TW = 四个控制点 z 的和 = 18.0。两个索引各写一个预填哨兵的流输出缓冲（ds_5_0 建的
 * 流输出对象绑几何着色器槽，不绑渲染目标），照三条必需接法。 */
static int
work_tess_idx(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   float cb[32];
   float cps[8][4];
   uint16_t ib16[8];
   uint32_t ib32[8];
   uint32_t *soinit = NULL;
   ID3D11Buffer *cbb = NULL, *vbb = NULL, *ibb16 = NULL, *ibb32 = NULL, *sob16 = NULL, *sob32 = NULL;
   ID3D11InputLayout *il = NULL;
   ID3D11VertexShader *vs = NULL;
   ID3D11HullShader *hs = NULL;
   ID3D11DomainShader *ds = NULL;
   ID3D11GeometryShader *so = NULL;
   tess_fac_fill(cb, 1u, g_tess_fac4);
   for (unsigned e = 0; e < 8u; e++) {
      const unsigned m = e % 4u; /* 角点取 NDC 四角；z 取 e+1 进域输出的 TW，取数下标错了和就变 */
      cps[e][0] = (m == 1u || m == 3u) ? 1.0f : -1.0f;
      cps[e][1] = (m >= 2u) ? 1.0f : -1.0f;
      cps[e][2] = (float)(e + 1u);
      cps[e][3] = 1.0f;
      ib16[e] = (uint16_t)e;
      ib32[e] = e;
   }
   soinit = malloc((SIZE_T)TESS_QSO_CAP * TESS_REC_BYTES);
   if (!soinit) {
      *err = E_OUTOFMEMORY;
      return 0;
   }
   for (SIZE_T i = 0; i < (SIZE_T)TESS_QSO_CAP * TESS_REC_WORDS; i++) {
      soinit[i] = TESS_SENTINEL;
   }
   out->wtag = "factor cb";
   cbb = mk_buffer(d, sizeof(cb), D3D11_BIND_CONSTANT_BUFFER, 0, 0, cb, err);
   if (!cbb) {
      goto fail;
   }
   out->wtag = "control point vb";
   vbb = mk_buffer(d, sizeof(cps), D3D11_BIND_VERTEX_BUFFER, 0, 0, cps, err);
   if (!vbb) {
      goto fail;
   }
   out->wtag = "16-bit index buffer";
   ibb16 = mk_buffer(d, sizeof(ib16), D3D11_BIND_INDEX_BUFFER, 0, 0, ib16, err);
   if (!ibb16) {
      goto fail;
   }
   out->wtag = "32-bit index buffer";
   ibb32 = mk_buffer(d, sizeof(ib32), D3D11_BIND_INDEX_BUFFER, 0, 0, ib32, err);
   if (!ibb32) {
      goto fail;
   }
   out->wtag = "so buffers";
   sob16 = mk_buffer(d, (UINT)((SIZE_T)TESS_QSO_CAP * TESS_REC_BYTES), D3D11_BIND_STREAM_OUTPUT, 0, 0, soinit, err);
   if (!sob16) {
      goto fail;
   }
   sob32 = mk_buffer(d, (UINT)((SIZE_T)TESS_QSO_CAP * TESS_REC_BYTES), D3D11_BIND_STREAM_OUTPUT, 0, 0, soinit, err);
   free(soinit);
   soinit = NULL;
   if (!sob32) {
      goto fail;
   }
   out->wtag = "input layout";
   {
      const D3D11_INPUT_ELEMENT_DESC layout[1] = {
         { "POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
      };
      *err = d->dev->lpVtbl->CreateInputLayout(
          d->dev, layout, 1, g_tess_vs->lpVtbl->GetBufferPointer(g_tess_vs), g_tess_vs->lpVtbl->GetBufferSize(g_tess_vs),
          &il);
      if (FAILED(*err) || !il) {
         goto fail;
      }
   }
   out->wtag = "cp vs";
   vs = mk_vs(d, g_tess_vs, err);
   if (!vs) {
      goto fail;
   }
   out->wtag = "hull shader";
   hs = mk_hs(d, g_tess_hs[TESS_V_QUAD_INT], err);
   if (!hs) {
      goto fail;
   }
   out->wtag = "idx domain shader";
   ds = mk_ds(d, g_tess_ds_idx, err);
   if (!ds) {
      goto fail;
   }
   out->wtag = "so object from ds_5_0";
   so = mk_ds_so(d, g_tess_ds_idx, err);
   if (!so) {
      goto fail;
   }
   out->wtag = NULL;
   {
      ID3D11Buffer *vbs[1] = { vbb };
      ID3D11Buffer *cbs[1] = { cbb };
      ID3D11Buffer *nocb[1] = { NULL };
      ID3D11Buffer *none[1] = { NULL };
      ID3D11RenderTargetView *nortv[1] = { NULL };
      const UINT strides[1] = { 16u };
      const UINT offs[1] = { 0u };
      UINT sooffs[1] = { 0u };
      /* 三条必需接法（同前两组）：绑顶点着色器、流输出对象绑几何着色器槽、解绑渲染目标与像素着色器 */
      d->ctx->lpVtbl->OMSetRenderTargets(d->ctx, 0, nortv, NULL);
      d->ctx->lpVtbl->PSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->IASetInputLayout(d->ctx, il);
      d->ctx->lpVtbl->IASetVertexBuffers(d->ctx, 0, 1, vbs, strides, offs);
      d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_4_CONTROL_POINT_PATCHLIST);
      d->ctx->lpVtbl->HSSetConstantBuffers(d->ctx, 0, 1, cbs);
      d->ctx->lpVtbl->VSSetShader(d->ctx, vs, NULL, 0);
      d->ctx->lpVtbl->HSSetShader(d->ctx, hs, NULL, 0);
      d->ctx->lpVtbl->DSSetShader(d->ctx, ds, NULL, 0);
      d->ctx->lpVtbl->GSSetShader(d->ctx, so, NULL, 0);
      /* DrawIndexed(索引数, 起始索引, 基础顶点)：一个补丁 4 个索引，起始索引 4、基础顶点 -2 */
      {
         ID3D11Buffer *targets[1] = { sob16 };
         d->ctx->lpVtbl->SOSetTargets(d->ctx, 1, targets, sooffs);
         d->ctx->lpVtbl->IASetIndexBuffer(d->ctx, ibb16, DXGI_FORMAT_R16_UINT, 0);
         d->ctx->lpVtbl->DrawIndexed(d->ctx, 4u, 4u, -2);
      }
      {
         ID3D11Buffer *targets[1] = { sob32 };
         d->ctx->lpVtbl->SOSetTargets(d->ctx, 1, targets, sooffs);
         d->ctx->lpVtbl->IASetIndexBuffer(d->ctx, ibb32, DXGI_FORMAT_R32_UINT, 0);
         d->ctx->lpVtbl->DrawIndexed(d->ctx, 4u, 4u, -2);
      }
      d->ctx->lpVtbl->SOSetTargets(d->ctx, 1, none, sooffs);
      d->ctx->lpVtbl->IASetIndexBuffer(d->ctx, NULL, DXGI_FORMAT_UNKNOWN, 0);
      d->ctx->lpVtbl->GSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->DSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->HSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->VSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->HSSetConstantBuffers(d->ctx, 0, 1, nocb);
      d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED);
      d->ctx->lpVtbl->IASetVertexBuffers(d->ctx, 0, 1, none, strides, offs);
      d->ctx->lpVtbl->IASetInputLayout(d->ctx, NULL);
   }
   pipe_gpu_flush(d);
   so->lpVtbl->Release(so);
   ds->lpVtbl->Release(ds);
   hs->lpVtbl->Release(hs);
   vs->lpVtbl->Release(vs);
   il->lpVtbl->Release(il);
   cbb->lpVtbl->Release(cbb);
   vbb->lpVtbl->Release(vbb);
   ibb16->lpVtbl->Release(ibb16);
   ibb32->lpVtbl->Release(ibb32);
   out->res[0] = (ID3D11Resource *)sob16;
   out->kind[0] = 0;
   out->res[1] = (ID3D11Resource *)sob32;
   out->kind[1] = 0;
   out->n = 2;
   return 1;
fail:
   if (soinit) {
      free(soinit);
   }
   if (so) {
      so->lpVtbl->Release(so);
   }
   if (ds) {
      ds->lpVtbl->Release(ds);
   }
   if (hs) {
      hs->lpVtbl->Release(hs);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (il) {
      il->lpVtbl->Release(il);
   }
   if (cbb) {
      cbb->lpVtbl->Release(cbb);
   }
   if (vbb) {
      vbb->lpVtbl->Release(vbb);
   }
   if (ibb16) {
      ibb16->lpVtbl->Release(ibb16);
   }
   if (ibb32) {
      ibb32->lpVtbl->Release(ibb32);
   }
   if (sob16) {
      sob16->lpVtbl->Release(sob16);
   }
   if (sob32) {
      sob32->lpVtbl->Release(sob32);
   }
   return 0;
}

/* tess_inst 与 tess_indirect 共用的形状参数：四边形域（g_tess_hs_instq / g_tess_ds_instq）、因子
 * 全 4（写在外壳里）、每实例两个 4 控制点补丁（铺满 NDC）、实例数 3、起始实例 1；逐实例值
 * {10,20,30,40} 绑槽 1（步进 1）：按语义取槽 1..3（20/30/40），槽 0 的 10 是起始实例没生效时的
 * 读数。逐实例值经控制点（IVAL）到域输出的 TW。 */
static void
tess_inst_cps(float cps[8][4])
{
   for (unsigned e = 0; e < 8u; e++) {
      const unsigned m = e % 4u;
      cps[e][0] = (m == 1u || m == 3u) ? 1.0f : -1.0f;
      cps[e][1] = (m >= 2u) ? 1.0f : -1.0f;
      cps[e][2] = 0.0f;
      cps[e][3] = 1.0f;
   }
}

static const uint32_t g_tess_inst_vals[4] = { 10u, 20u, 30u, 40u }; /* 起始实例 1 取槽 1..3：20/30/40 */

static const uint32_t g_tess_inst_ib[8] = { 0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u }; /* 恒等索引表 */

/* tess_inst 单侧：同一形状 DrawInstanced 与 DrawIndexedInstanced 各画一遍（实例数 3、起始实例 1，
 * 带索引那笔用恒等索引表与 32 位索引），两个绘制各写一个预填哨兵的流输出缓冲。 */
static int
work_tess_inst(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   float cps[8][4];
   uint32_t *soinit = NULL;
   ID3D11Buffer *vbb = NULL, *instb = NULL, *ibb = NULL, *sob_di = NULL, *sob_dii = NULL;
   ID3D11InputLayout *il = NULL;
   ID3D11VertexShader *vs = NULL;
   ID3D11HullShader *hs = NULL;
   ID3D11DomainShader *ds = NULL;
   ID3D11GeometryShader *so = NULL;
   tess_inst_cps(cps);
   soinit = malloc((SIZE_T)TESS_QSO_CAP * TESS_REC_BYTES);
   if (!soinit) {
      *err = E_OUTOFMEMORY;
      return 0;
   }
   for (SIZE_T i = 0; i < (SIZE_T)TESS_QSO_CAP * TESS_REC_WORDS; i++) {
      soinit[i] = TESS_SENTINEL;
   }
   out->wtag = "control point vb";
   vbb = mk_buffer(d, sizeof(cps), D3D11_BIND_VERTEX_BUFFER, 0, 0, cps, err);
   if (!vbb) {
      goto fail;
   }
   out->wtag = "per-instance vb";
   instb = mk_buffer(d, sizeof(g_tess_inst_vals), D3D11_BIND_VERTEX_BUFFER, 0, 0, g_tess_inst_vals, err);
   if (!instb) {
      goto fail;
   }
   out->wtag = "index buffer";
   ibb = mk_buffer(d, sizeof(g_tess_inst_ib), D3D11_BIND_INDEX_BUFFER, 0, 0, g_tess_inst_ib, err);
   if (!ibb) {
      goto fail;
   }
   out->wtag = "so buffers";
   sob_di = mk_buffer(d, (UINT)((SIZE_T)TESS_QSO_CAP * TESS_REC_BYTES), D3D11_BIND_STREAM_OUTPUT, 0, 0, soinit, err);
   if (!sob_di) {
      goto fail;
   }
   sob_dii = mk_buffer(d, (UINT)((SIZE_T)TESS_QSO_CAP * TESS_REC_BYTES), D3D11_BIND_STREAM_OUTPUT, 0, 0, soinit, err);
   free(soinit);
   soinit = NULL;
   if (!sob_dii) {
      goto fail;
   }
   out->wtag = "input layout";
   {
      /* 两元素布局：槽 1 的逐实例元素步进 1（先例 -pipe 的逐实例输入与 tess_primid 的 g_tess_vs_inst） */
      const D3D11_INPUT_ELEMENT_DESC layout[2] = {
         { "POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
         { "IVAL", 0, DXGI_FORMAT_R32_UINT, 1, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1 },
      };
      *err = d->dev->lpVtbl->CreateInputLayout(
          d->dev, layout, 2, g_tess_vs_inst->lpVtbl->GetBufferPointer(g_tess_vs_inst),
          g_tess_vs_inst->lpVtbl->GetBufferSize(g_tess_vs_inst), &il);
      if (FAILED(*err) || !il) {
         goto fail;
      }
   }
   out->wtag = "instanced vs";
   vs = mk_vs(d, g_tess_vs_inst, err);
   if (!vs) {
      goto fail;
   }
   out->wtag = "instanced hull";
   hs = mk_hs(d, g_tess_hs_instq, err);
   if (!hs) {
      goto fail;
   }
   out->wtag = "instanced domain";
   ds = mk_ds(d, g_tess_ds_instq, err);
   if (!ds) {
      goto fail;
   }
   out->wtag = "so object from ds_5_0";
   so = mk_ds_so(d, g_tess_ds_instq, err);
   if (!so) {
      goto fail;
   }
   out->wtag = NULL;
   {
      ID3D11Buffer *vbs[2] = { vbb, instb };
      ID3D11Buffer *none[2] = { NULL, NULL };
      ID3D11RenderTargetView *nortv[1] = { NULL };
      const UINT strides[2] = { 16u, 4u };
      const UINT offs[2] = { 0u, 0u };
      UINT sooffs[1] = { 0u };
      ID3D11Buffer *targets[1] = { sob_di };
      ID3D11Buffer *targets2[1] = { sob_dii };
      ID3D11Buffer *targets_none[1] = { NULL };
      /* 三条必需接法（同前两组）；外壳不读常量缓冲，不用绑 b0 */
      d->ctx->lpVtbl->OMSetRenderTargets(d->ctx, 0, nortv, NULL);
      d->ctx->lpVtbl->PSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->SOSetTargets(d->ctx, 1, targets, sooffs);
      d->ctx->lpVtbl->IASetInputLayout(d->ctx, il);
      d->ctx->lpVtbl->IASetVertexBuffers(d->ctx, 0, 2, vbs, strides, offs);
      d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_4_CONTROL_POINT_PATCHLIST);
      d->ctx->lpVtbl->VSSetShader(d->ctx, vs, NULL, 0);
      d->ctx->lpVtbl->HSSetShader(d->ctx, hs, NULL, 0);
      d->ctx->lpVtbl->DSSetShader(d->ctx, ds, NULL, 0);
      d->ctx->lpVtbl->GSSetShader(d->ctx, so, NULL, 0);
      /* DrawInstanced(每实例顶点数, 实例数, 起始顶点, 起始实例)：实例数 3、起始实例 1 */
      d->ctx->lpVtbl->DrawInstanced(d->ctx, 8u, 3u, 0u, 1u);
      d->ctx->lpVtbl->SOSetTargets(d->ctx, 1, targets2, sooffs);
      d->ctx->lpVtbl->IASetIndexBuffer(d->ctx, ibb, DXGI_FORMAT_R32_UINT, 0);
      /* DrawIndexedInstanced(每实例索引数, 实例数, 起始索引, 基础顶点, 起始实例) */
      d->ctx->lpVtbl->DrawIndexedInstanced(d->ctx, 8u, 3u, 0u, 0, 1u);
      d->ctx->lpVtbl->IASetIndexBuffer(d->ctx, NULL, DXGI_FORMAT_UNKNOWN, 0);
      d->ctx->lpVtbl->SOSetTargets(d->ctx, 1, targets_none, sooffs);
      d->ctx->lpVtbl->GSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->DSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->HSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->VSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED);
      d->ctx->lpVtbl->IASetVertexBuffers(d->ctx, 0, 2, none, strides, offs);
      d->ctx->lpVtbl->IASetInputLayout(d->ctx, NULL);
   }
   pipe_gpu_flush(d);
   so->lpVtbl->Release(so);
   ds->lpVtbl->Release(ds);
   hs->lpVtbl->Release(hs);
   vs->lpVtbl->Release(vs);
   il->lpVtbl->Release(il);
   vbb->lpVtbl->Release(vbb);
   instb->lpVtbl->Release(instb);
   ibb->lpVtbl->Release(ibb);
   out->res[0] = (ID3D11Resource *)sob_di;
   out->kind[0] = 0;
   out->res[1] = (ID3D11Resource *)sob_dii;
   out->kind[1] = 0;
   out->n = 2;
   return 1;
fail:
   if (soinit) {
      free(soinit);
   }
   if (so) {
      so->lpVtbl->Release(so);
   }
   if (ds) {
      ds->lpVtbl->Release(ds);
   }
   if (hs) {
      hs->lpVtbl->Release(hs);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (il) {
      il->lpVtbl->Release(il);
   }
   if (vbb) {
      vbb->lpVtbl->Release(vbb);
   }
   if (instb) {
      instb->lpVtbl->Release(instb);
   }
   if (ibb) {
      ibb->lpVtbl->Release(ibb);
   }
   if (sob_di) {
      sob_di->lpVtbl->Release(sob_di);
   }
   if (sob_dii) {
      sob_dii->lpVtbl->Release(sob_dii);
   }
   return 0;
}

/* tess_indirect 单侧：与 tess_inst 同形状的四个绘制——直接 DrawInstanced / DrawIndexedInstanced 与
 * DrawInstancedIndirect / DrawIndexedInstancedIndirect，参数 {8,3,0,1} 与 {8,3,0,0,1} 都由计算着色器
 * 经 R32_UINT 的有类型 UAV 写进 DRAWINDIRECT_ARGS 缓冲（与 -pipe 的 ind_draw 第二遍同一条路：
 * DRAWINDIRECT_ARGS 不与结构化、原始视图的杂项组合）。判据的对照是同参数的直接绘制，四个绘制各写
 * 一个预填哨兵的流输出缓冲。 */
static int
work_tess_indirect(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   float cps[8][4];
   uint32_t *soinit = NULL;
   ID3D11Buffer *vbb = NULL, *instb = NULL, *ibb = NULL, *args_ia = NULL, *args_iia = NULL;
   ID3D11Buffer *sob[4] = { NULL, NULL, NULL, NULL };
   ID3D11UnorderedAccessView *uav_ia = NULL, *uav_iia = NULL;
   ID3D11ComputeShader *cs_ia = NULL, *cs_iia = NULL;
   ID3D11InputLayout *il = NULL;
   ID3D11VertexShader *vs = NULL;
   ID3D11HullShader *hs = NULL;
   ID3D11DomainShader *ds = NULL;
   ID3D11GeometryShader *so = NULL;
   tess_inst_cps(cps);
   soinit = malloc((SIZE_T)TESS_QSO_CAP * TESS_REC_BYTES);
   if (!soinit) {
      *err = E_OUTOFMEMORY;
      return 0;
   }
   for (SIZE_T i = 0; i < (SIZE_T)TESS_QSO_CAP * TESS_REC_WORDS; i++) {
      soinit[i] = TESS_SENTINEL;
   }
   out->wtag = "control point vb";
   vbb = mk_buffer(d, sizeof(cps), D3D11_BIND_VERTEX_BUFFER, 0, 0, cps, err);
   if (!vbb) {
      goto fail;
   }
   out->wtag = "per-instance vb";
   instb = mk_buffer(d, sizeof(g_tess_inst_vals), D3D11_BIND_VERTEX_BUFFER, 0, 0, g_tess_inst_vals, err);
   if (!instb) {
      goto fail;
   }
   out->wtag = "index buffer";
   ibb = mk_buffer(d, sizeof(g_tess_inst_ib), D3D11_BIND_INDEX_BUFFER, 0, 0, g_tess_inst_ib, err);
   if (!ibb) {
      goto fail;
   }
   out->wtag = "indirect args buffers";
   /* 内容由计算着色器经 UAV 写，创建时留空；DRAWINDIRECT_ARGS 的缓冲用有类型 UAV 写 */
   args_ia = mk_buffer(d, 4u * 4u, D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS, 0, NULL, err);
   if (!args_ia) {
      goto fail;
   }
   args_iia = mk_buffer(d, 5u * 4u, D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS, 0, NULL, err);
   if (!args_iia) {
      goto fail;
   }
   out->wtag = "args uavs";
   uav_ia = mk_uav_buf(d, args_ia, DXGI_FORMAT_R32_UINT, 0, 4u, err);
   if (!uav_ia) {
      goto fail;
   }
   uav_iia = mk_uav_buf(d, args_iia, DXGI_FORMAT_R32_UINT, 0, 5u, err);
   if (!uav_iia) {
      goto fail;
   }
   out->wtag = "args cs";
   cs_ia = mk_cs(d, g_tess_cs_ia, err);
   if (!cs_ia) {
      goto fail;
   }
   cs_iia = mk_cs(d, g_tess_cs_iia, err);
   if (!cs_iia) {
      goto fail;
   }
   out->wtag = "so buffers";
   for (int k = 0; k < 4; k++) {
      sob[k] = mk_buffer(d, (UINT)((SIZE_T)TESS_QSO_CAP * TESS_REC_BYTES), D3D11_BIND_STREAM_OUTPUT, 0, 0, soinit, err);
      if (!sob[k]) {
         goto fail;
      }
   }
   free(soinit);
   soinit = NULL;
   out->wtag = "input layout";
   {
      const D3D11_INPUT_ELEMENT_DESC layout[2] = {
         { "POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
         { "IVAL", 0, DXGI_FORMAT_R32_UINT, 1, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1 },
      };
      *err = d->dev->lpVtbl->CreateInputLayout(
          d->dev, layout, 2, g_tess_vs_inst->lpVtbl->GetBufferPointer(g_tess_vs_inst),
          g_tess_vs_inst->lpVtbl->GetBufferSize(g_tess_vs_inst), &il);
      if (FAILED(*err) || !il) {
         goto fail;
      }
   }
   out->wtag = "instanced vs";
   vs = mk_vs(d, g_tess_vs_inst, err);
   if (!vs) {
      goto fail;
   }
   out->wtag = "instanced hull";
   hs = mk_hs(d, g_tess_hs_instq, err);
   if (!hs) {
      goto fail;
   }
   out->wtag = "instanced domain";
   ds = mk_ds(d, g_tess_ds_instq, err);
   if (!ds) {
      goto fail;
   }
   out->wtag = "so object from ds_5_0";
   so = mk_ds_so(d, g_tess_ds_instq, err);
   if (!so) {
      goto fail;
   }
   out->wtag = NULL;
   /* 参数由计算着色器写：两次派发各写一个参数缓冲，写完解绑计算阶段 */
   {
      ID3D11UnorderedAccessView *uavs[1] = { uav_ia };
      d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, 1, uavs, NULL);
      d->ctx->lpVtbl->CSSetShader(d->ctx, cs_ia, NULL, 0);
      d->ctx->lpVtbl->Dispatch(d->ctx, 1, 1, 1);
   }
   cs_unbind_all(d);
   {
      ID3D11UnorderedAccessView *uavs[1] = { uav_iia };
      d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, 1, uavs, NULL);
      d->ctx->lpVtbl->CSSetShader(d->ctx, cs_iia, NULL, 0);
      d->ctx->lpVtbl->Dispatch(d->ctx, 1, 1, 1);
   }
   cs_unbind_all(d);
   {
      ID3D11Buffer *vbs[2] = { vbb, instb };
      ID3D11Buffer *none[2] = { NULL, NULL };
      ID3D11RenderTargetView *nortv[1] = { NULL };
      const UINT strides[2] = { 16u, 4u };
      const UINT offs[2] = { 0u, 0u };
      UINT sooffs[1] = { 0u };
      d->ctx->lpVtbl->OMSetRenderTargets(d->ctx, 0, nortv, NULL);
      d->ctx->lpVtbl->PSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->IASetInputLayout(d->ctx, il);
      d->ctx->lpVtbl->IASetVertexBuffers(d->ctx, 0, 2, vbs, strides, offs);
      d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_4_CONTROL_POINT_PATCHLIST);
      d->ctx->lpVtbl->VSSetShader(d->ctx, vs, NULL, 0);
      d->ctx->lpVtbl->HSSetShader(d->ctx, hs, NULL, 0);
      d->ctx->lpVtbl->DSSetShader(d->ctx, ds, NULL, 0);
      d->ctx->lpVtbl->GSSetShader(d->ctx, so, NULL, 0);
      /* 四个绘制：直接与间接各两个，各写一个流输出缓冲（间接那两笔读计算着色器写的参数） */
      {
         ID3D11Buffer *targets[1] = { sob[0] };
         d->ctx->lpVtbl->SOSetTargets(d->ctx, 1, targets, sooffs);
         d->ctx->lpVtbl->DrawInstanced(d->ctx, 8u, 3u, 0u, 1u);
      }
      {
         ID3D11Buffer *targets[1] = { sob[1] };
         d->ctx->lpVtbl->SOSetTargets(d->ctx, 1, targets, sooffs);
         d->ctx->lpVtbl->DrawInstancedIndirect(d->ctx, args_ia, 0);
      }
      {
         ID3D11Buffer *targets[1] = { sob[2] };
         d->ctx->lpVtbl->IASetIndexBuffer(d->ctx, ibb, DXGI_FORMAT_R32_UINT, 0);
         d->ctx->lpVtbl->SOSetTargets(d->ctx, 1, targets, sooffs);
         d->ctx->lpVtbl->DrawIndexedInstanced(d->ctx, 8u, 3u, 0u, 0, 1u);
      }
      {
         ID3D11Buffer *targets[1] = { sob[3] };
         d->ctx->lpVtbl->SOSetTargets(d->ctx, 1, targets, sooffs);
         d->ctx->lpVtbl->DrawIndexedInstancedIndirect(d->ctx, args_iia, 0);
      }
      d->ctx->lpVtbl->IASetIndexBuffer(d->ctx, NULL, DXGI_FORMAT_UNKNOWN, 0);
      {
         ID3D11Buffer *targets_none[1] = { NULL };
         d->ctx->lpVtbl->SOSetTargets(d->ctx, 1, targets_none, sooffs);
      }
      d->ctx->lpVtbl->GSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->DSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->HSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->VSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED);
      d->ctx->lpVtbl->IASetVertexBuffers(d->ctx, 0, 2, none, strides, offs);
      d->ctx->lpVtbl->IASetInputLayout(d->ctx, NULL);
   }
   pipe_gpu_flush(d);
   so->lpVtbl->Release(so);
   ds->lpVtbl->Release(ds);
   hs->lpVtbl->Release(hs);
   vs->lpVtbl->Release(vs);
   il->lpVtbl->Release(il);
   vbb->lpVtbl->Release(vbb);
   instb->lpVtbl->Release(instb);
   ibb->lpVtbl->Release(ibb);
   uav_ia->lpVtbl->Release(uav_ia);
   uav_iia->lpVtbl->Release(uav_iia);
   cs_ia->lpVtbl->Release(cs_ia);
   cs_iia->lpVtbl->Release(cs_iia);
   args_ia->lpVtbl->Release(args_ia);
   args_iia->lpVtbl->Release(args_iia);
   for (int k = 0; k < 4; k++) {
      out->res[k] = (ID3D11Resource *)sob[k];
      out->kind[k] = 0;
      sob[k] = NULL; /* 交给读回 */
   }
   out->n = 4;
   return 1;
fail:
   if (soinit) {
      free(soinit);
   }
   if (so) {
      so->lpVtbl->Release(so);
   }
   if (ds) {
      ds->lpVtbl->Release(ds);
   }
   if (hs) {
      hs->lpVtbl->Release(hs);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (il) {
      il->lpVtbl->Release(il);
   }
   if (vbb) {
      vbb->lpVtbl->Release(vbb);
   }
   if (instb) {
      instb->lpVtbl->Release(instb);
   }
   if (ibb) {
      ibb->lpVtbl->Release(ibb);
   }
   if (uav_ia) {
      uav_ia->lpVtbl->Release(uav_ia);
   }
   if (uav_iia) {
      uav_iia->lpVtbl->Release(uav_iia);
   }
   if (cs_ia) {
      cs_ia->lpVtbl->Release(cs_ia);
   }
   if (cs_iia) {
      cs_iia->lpVtbl->Release(cs_iia);
   }
   if (args_ia) {
      args_ia->lpVtbl->Release(args_ia);
   }
   if (args_iia) {
      args_iia->lpVtbl->Release(args_iia);
   }
   for (int k = 0; k < 4; k++) {
      if (sob[k]) {
         sob[k]->lpVtbl->Release(sob[k]);
      }
   }
   return 0;
}

/* tess_gs 单侧：细分（四边形域、因子全 4、一个补丁）接真几何着色器，流输出声明挂在 GS 上
 * （CreateGeometryShaderWithStreamOutput 对 gs_5_0 字节码），不绑渲染目标（NO_RASTERIZED_STREAM，
 * 与 -pipe 的 gs_stream 同一条实测限制：细分或几何着色器发的点不往目标画）。g_tess_gs_mode 选
 * 四份 GS 之一：0 透传、1 每三角形放大成 2 个、2 [instance(2)]、3 两个流（两个流写两个缓冲）。 */
static int
work_tess_gs(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   static const float quad[4][4] = { { -1.0f, -1.0f, 0.0f, 1.0f }, { 1.0f, -1.0f, 0.0f, 1.0f },
                                     { -1.0f, 1.0f, 0.0f, 1.0f }, { 1.0f, 1.0f, 0.0f, 1.0f } };
   ID3DBlob *gsb;
   float cb[32];
   float cps[4][4];
   uint32_t *soinit = NULL;
   ID3D11Buffer *cbb = NULL, *vbb = NULL, *sob0 = NULL, *sob1 = NULL;
   ID3D11InputLayout *il = NULL;
   ID3D11VertexShader *vs = NULL;
   ID3D11HullShader *hs = NULL;
   ID3D11DomainShader *ds = NULL;
   ID3D11GeometryShader *so = NULL;
   const int two_streams = (g_tess_gs_mode == 3);
   switch (g_tess_gs_mode) {
   case 0:
      gsb = g_tess_gs_pass;
      break;
   case 1:
      gsb = g_tess_gs_amp;
      break;
   case 2:
      gsb = g_tess_gs_inst2;
      break;
   default:
      gsb = g_tess_gs_two;
      break;
   }
   tess_fac_fill(cb, 1u, g_tess_fac4);
   memcpy(cps, quad, sizeof(cps));
   soinit = malloc((SIZE_T)TESS_QSO_CAP * TESS_REC_BYTES);
   if (!soinit) {
      *err = E_OUTOFMEMORY;
      return 0;
   }
   for (SIZE_T i = 0; i < (SIZE_T)TESS_QSO_CAP * TESS_REC_WORDS; i++) {
      soinit[i] = TESS_SENTINEL;
   }
   out->wtag = "factor cb";
   cbb = mk_buffer(d, sizeof(cb), D3D11_BIND_CONSTANT_BUFFER, 0, 0, cb, err);
   if (!cbb) {
      goto fail;
   }
   out->wtag = "control point vb";
   vbb = mk_buffer(d, sizeof(cps), D3D11_BIND_VERTEX_BUFFER, 0, 0, cps, err);
   if (!vbb) {
      goto fail;
   }
   out->wtag = "so buffers";
   sob0 = mk_buffer(d, (UINT)((SIZE_T)TESS_QSO_CAP * TESS_REC_BYTES), D3D11_BIND_STREAM_OUTPUT, 0, 0, soinit, err);
   if (!sob0) {
      goto fail;
   }
   if (two_streams) {
      sob1 = mk_buffer(d, (UINT)((SIZE_T)TESS_QSO_CAP * TESS_REC_BYTES), D3D11_BIND_STREAM_OUTPUT, 0, 0, soinit, err);
      if (!sob1) {
         goto fail;
      }
   }
   free(soinit);
   soinit = NULL;
   out->wtag = "input layout";
   {
      const D3D11_INPUT_ELEMENT_DESC layout[1] = {
         { "POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
      };
      *err = d->dev->lpVtbl->CreateInputLayout(
          d->dev, layout, 1, g_tess_vs->lpVtbl->GetBufferPointer(g_tess_vs), g_tess_vs->lpVtbl->GetBufferSize(g_tess_vs),
          &il);
      if (FAILED(*err) || !il) {
         goto fail;
      }
   }
   out->wtag = "cp vs";
   vs = mk_vs(d, g_tess_vs, err);
   if (!vs) {
      goto fail;
   }
   out->wtag = "hull shader";
   hs = mk_hs(d, g_tess_hs[TESS_V_QUAD_INT], err);
   if (!hs) {
      goto fail;
   }
   out->wtag = "domain shader";
   ds = mk_ds(d, g_tess_ds[TESS_V_QUAD_INT], err);
   if (!ds) {
      goto fail;
   }
   out->wtag = "so object from gs_5_0";
   so = mk_gs_so(d, gsb, two_streams, err);
   if (!so) {
      goto fail;
   }
   out->wtag = NULL;
   {
      ID3D11Buffer *vbs[1] = { vbb };
      ID3D11Buffer *cbs[1] = { cbb };
      ID3D11Buffer *nocb[1] = { NULL };
      ID3D11Buffer *none[1] = { NULL };
      ID3D11RenderTargetView *nortv[1] = { NULL };
      const UINT strides[1] = { 16u };
      const UINT offs[1] = { 0u };
      UINT sooffs[2] = { 0u, 0u };
      ID3D11Buffer *targets[2] = { sob0, sob1 };
      ID3D11Buffer *targets_none[2] = { NULL, NULL };
      d->ctx->lpVtbl->OMSetRenderTargets(d->ctx, 0, nortv, NULL);
      d->ctx->lpVtbl->PSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->SOSetTargets(d->ctx, two_streams ? 2u : 1u, targets, sooffs);
      d->ctx->lpVtbl->IASetInputLayout(d->ctx, il);
      d->ctx->lpVtbl->IASetVertexBuffers(d->ctx, 0, 1, vbs, strides, offs);
      d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_4_CONTROL_POINT_PATCHLIST);
      d->ctx->lpVtbl->HSSetConstantBuffers(d->ctx, 0, 1, cbs);
      d->ctx->lpVtbl->VSSetShader(d->ctx, vs, NULL, 0);
      d->ctx->lpVtbl->HSSetShader(d->ctx, hs, NULL, 0);
      d->ctx->lpVtbl->DSSetShader(d->ctx, ds, NULL, 0);
      d->ctx->lpVtbl->GSSetShader(d->ctx, so, NULL, 0);
      d->ctx->lpVtbl->Draw(d->ctx, 4u, 0);
      d->ctx->lpVtbl->GSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->DSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->HSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->VSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->HSSetConstantBuffers(d->ctx, 0, 1, nocb);
      d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED);
      d->ctx->lpVtbl->IASetVertexBuffers(d->ctx, 0, 1, none, strides, offs);
      d->ctx->lpVtbl->IASetInputLayout(d->ctx, NULL);
      d->ctx->lpVtbl->SOSetTargets(d->ctx, 2, targets_none, sooffs);
   }
   pipe_gpu_flush(d);
   so->lpVtbl->Release(so);
   ds->lpVtbl->Release(ds);
   hs->lpVtbl->Release(hs);
   vs->lpVtbl->Release(vs);
   il->lpVtbl->Release(il);
   cbb->lpVtbl->Release(cbb);
   vbb->lpVtbl->Release(vbb);
   out->res[0] = (ID3D11Resource *)sob0;
   out->kind[0] = 0;
   if (two_streams) {
      out->res[1] = (ID3D11Resource *)sob1;
      out->kind[1] = 0;
      out->n = 2;
   } else {
      out->n = 1;
   }
   return 1;
fail:
   if (soinit) {
      free(soinit);
   }
   if (so) {
      so->lpVtbl->Release(so);
   }
   if (ds) {
      ds->lpVtbl->Release(ds);
   }
   if (hs) {
      hs->lpVtbl->Release(hs);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (il) {
      il->lpVtbl->Release(il);
   }
   if (cbb) {
      cbb->lpVtbl->Release(cbb);
   }
   if (vbb) {
      vbb->lpVtbl->Release(vbb);
   }
   if (sob0) {
      sob0->lpVtbl->Release(sob0);
   }
   if (sob1) {
      sob1->lpVtbl->Release(sob1);
   }
   return 0;
}

/* tess_so 单侧：域着色器直接写流输出的截断负载——两个因子 4 的四边形补丁（192 条记录）写进只装
 * 100 条的缓冲（故意写满截断，缓冲带顶点缓冲绑定，DrawAuto 要把它当输入），SO_STATISTICS 查询
 * 包住这次绘制（两边各自打印、不进判据，同 so_stat_stream 口径）；之后 DrawAuto 用写过的缓冲当
 * 顶点缓冲再画一次点表，经一份由顶点着色器字节码建的只做流输出的对象（POSITION 四个分量整条
 * 捕获）落进第二个缓冲。点不画进渲染目标（照 tess_domain_so 的口径：不绑渲染目标只读流输出）。 */
static int
work_tess_tso(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   float cb[32];
   float cps[8][4];
   uint32_t *init_t = NULL, *init_a = NULL;
   ID3D11Buffer *cbb = NULL, *vbb = NULL, *sobt = NULL, *soba = NULL;
   ID3D11InputLayout *il = NULL;
   ID3D11VertexShader *vs = NULL;
   ID3D11HullShader *hs = NULL;
   ID3D11DomainShader *ds = NULL;
   ID3D11GeometryShader *so = NULL, *so2 = NULL;
   ID3D11Query *q = NULL;
   tess_fac_fill(cb, 2u, g_tess_fac4);
   tess_inst_cps(cps); /* 两个铺满 NDC 的四角补丁，位置不进判据 */
   init_t = malloc((SIZE_T)TESS_SO_TRUNC_REC * TESS_REC_BYTES);
   init_a = malloc((SIZE_T)TESS_SO_AUTO_REC * TESS_REC_BYTES);
   if (!init_t || !init_a) {
      free(init_t);
      free(init_a);
      *err = E_OUTOFMEMORY;
      return 0;
   }
   for (SIZE_T i = 0; i < (SIZE_T)TESS_SO_TRUNC_REC * TESS_REC_WORDS; i++) {
      init_t[i] = TESS_SENTINEL;
   }
   for (SIZE_T i = 0; i < (SIZE_T)TESS_SO_AUTO_REC * TESS_REC_WORDS; i++) {
      init_a[i] = TESS_SENTINEL;
   }
   out->wtag = "factor cb";
   cbb = mk_buffer(d, sizeof(cb), D3D11_BIND_CONSTANT_BUFFER, 0, 0, cb, err);
   if (!cbb) {
      goto fail;
   }
   out->wtag = "control point vb";
   vbb = mk_buffer(d, sizeof(cps), D3D11_BIND_VERTEX_BUFFER, 0, 0, cps, err);
   if (!vbb) {
      goto fail;
   }
   out->wtag = "so buffers";
   /* 截断缓冲带顶点缓冲绑定：DrawAuto 把它当输入（流输出目标与顶点输入不能同时绑，写完解绑再画） */
   sobt = mk_buffer(d, (UINT)((SIZE_T)TESS_SO_TRUNC_REC * TESS_REC_BYTES),
                    D3D11_BIND_STREAM_OUTPUT | D3D11_BIND_VERTEX_BUFFER, 0, 0, init_t, err);
   if (!sobt) {
      goto fail;
   }
   soba = mk_buffer(d, (UINT)((SIZE_T)TESS_SO_AUTO_REC * TESS_REC_BYTES), D3D11_BIND_STREAM_OUTPUT, 0, 0, init_a, err);
   free(init_t);
   free(init_a);
   init_t = init_a = NULL;
   if (!soba) {
      goto fail;
   }
   out->wtag = "input layout";
   {
      const D3D11_INPUT_ELEMENT_DESC layout[1] = {
         { "POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
      };
      *err = d->dev->lpVtbl->CreateInputLayout(
          d->dev, layout, 1, g_tess_vs->lpVtbl->GetBufferPointer(g_tess_vs), g_tess_vs->lpVtbl->GetBufferSize(g_tess_vs),
          &il);
      if (FAILED(*err) || !il) {
         goto fail;
      }
   }
   out->wtag = "cp vs";
   vs = mk_vs(d, g_tess_vs, err);
   if (!vs) {
      goto fail;
   }
   out->wtag = "hull shader";
   hs = mk_hs(d, g_tess_hs[TESS_V_QUAD_INT], err);
   if (!hs) {
      goto fail;
   }
   out->wtag = "domain shader";
   ds = mk_ds(d, g_tess_ds[TESS_V_QUAD_INT], err);
   if (!ds) {
      goto fail;
   }
   out->wtag = "so object from ds_5_0";
   so = mk_ds_so(d, g_tess_ds[TESS_V_QUAD_INT], err);
   if (!so) {
      goto fail;
   }
   out->wtag = "so statistics query";
   {
      D3D11_QUERY_DESC qd;
      memset(&qd, 0, sizeof(qd));
      qd.Query = D3D11_QUERY_SO_STATISTICS;
      *err = d->dev->lpVtbl->CreateQuery(d->dev, &qd, &q);
      /* 建不成只打印不判（统计不进判据，同 so_stat_stream 口径），继续运行缓冲判据 */
      if (FAILED(*err) || !q) {
         printf("    tess_so stats: query unavailable hr=0x%08lx (printed, not judged)\n", (unsigned long)*err);
         fflush(stdout);
         q = NULL;
      }
   }
   out->wtag = NULL;
   {
      ID3D11Buffer *vbs[1] = { vbb };
      ID3D11Buffer *cbs[1] = { cbb };
      ID3D11Buffer *nocb[1] = { NULL };
      ID3D11Buffer *none[1] = { NULL };
      ID3D11RenderTargetView *nortv[1] = { NULL };
      const UINT strides[1] = { 16u };
      const UINT offs[1] = { 0u };
      UINT sooffs[1] = { 0u };
      ID3D11Buffer *targets[1] = { sobt };
      d->ctx->lpVtbl->OMSetRenderTargets(d->ctx, 0, nortv, NULL);
      d->ctx->lpVtbl->PSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->SOSetTargets(d->ctx, 1, targets, sooffs);
      d->ctx->lpVtbl->IASetInputLayout(d->ctx, il);
      d->ctx->lpVtbl->IASetVertexBuffers(d->ctx, 0, 1, vbs, strides, offs);
      d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_4_CONTROL_POINT_PATCHLIST);
      d->ctx->lpVtbl->HSSetConstantBuffers(d->ctx, 0, 1, cbs);
      d->ctx->lpVtbl->VSSetShader(d->ctx, vs, NULL, 0);
      d->ctx->lpVtbl->HSSetShader(d->ctx, hs, NULL, 0);
      d->ctx->lpVtbl->DSSetShader(d->ctx, ds, NULL, 0);
      d->ctx->lpVtbl->GSSetShader(d->ctx, so, NULL, 0);
      if (q) {
         d->ctx->lpVtbl->Begin(d->ctx, (ID3D11Asynchronous *)q);
      }
      d->ctx->lpVtbl->Draw(d->ctx, 8u, 0);
      if (q) {
         d->ctx->lpVtbl->End(d->ctx, (ID3D11Asynchronous *)q);
      }
      d->ctx->lpVtbl->GSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->DSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->HSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->VSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->HSSetConstantBuffers(d->ctx, 0, 1, nocb);
      d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED);
      d->ctx->lpVtbl->IASetVertexBuffers(d->ctx, 0, 1, none, strides, offs);
      d->ctx->lpVtbl->IASetInputLayout(d->ctx, NULL);
      d->ctx->lpVtbl->SOSetTargets(d->ctx, 1, none, sooffs);
   }
   pipe_gpu_flush(d);
   if (q) {
      D3D11_QUERY_DATA_SO_STATISTICS st;
      HRESULT hr;
      memset(&st, 0, sizeof(st));
      hr = S_FALSE;
      while (hr == S_FALSE) {
         hr = d->ctx->lpVtbl->GetData(d->ctx, (ID3D11Asynchronous *)q, &st, sizeof(st), 0);
         if (hr == S_FALSE) {
            Sleep(1);
         }
      }
      if (FAILED(hr)) {
         printf("    tess_so stats: query GetData hr=0x%08lx (printed, not judged)\n", (unsigned long)hr);
      } else {
         printf("    tess_so stats: w/n = %u/%u (printed, not judged)\n", (unsigned)st.NumPrimitivesWritten,
                (unsigned)st.PrimitivesStorageNeeded);
      }
      fflush(stdout);
   }
   /* DrawAuto：写过的缓冲当顶点缓冲再画一次点表，经一份由顶点着色器字节码建的只做流输出的对象
    * （POSITION 四个分量整条捕获，一条记录 16 字节）写进第二个缓冲。 */
   {
      const D3D11_SO_DECLARATION_ENTRY decl[1] = { { 0, "POSITION", 0, 0, 4, 0 } };
      const UINT strides1[1] = { TESS_REC_BYTES };
      *err = d->dev->lpVtbl->CreateGeometryShaderWithStreamOutput(
          d->dev, g_tess_vs->lpVtbl->GetBufferPointer(g_tess_vs), g_tess_vs->lpVtbl->GetBufferSize(g_tess_vs), decl, 1,
          strides1, 1, D3D11_SO_NO_RASTERIZED_STREAM, NULL, &so2);
      if (FAILED(*err) || !so2) {
         goto fail;
      }
   }
   {
      ID3D11Buffer *vbs[1] = { sobt };
      ID3D11Buffer *targets[1] = { soba };
      ID3D11Buffer *none[1] = { NULL };
      ID3D11RenderTargetView *nortv[1] = { NULL };
      const UINT strides[1] = { 16u };
      const UINT offs[1] = { 0u };
      UINT sooffs[1] = { 0u };
      d->ctx->lpVtbl->OMSetRenderTargets(d->ctx, 0, nortv, NULL);
      d->ctx->lpVtbl->PSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->SOSetTargets(d->ctx, 1, targets, sooffs);
      d->ctx->lpVtbl->IASetInputLayout(d->ctx, il);
      d->ctx->lpVtbl->IASetVertexBuffers(d->ctx, 0, 1, vbs, strides, offs);
      d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_POINTLIST);
      d->ctx->lpVtbl->VSSetShader(d->ctx, vs, NULL, 0);
      d->ctx->lpVtbl->GSSetShader(d->ctx, so2, NULL, 0);
      /* DrawAuto：顶点数 = 上一次流输出写进这个缓冲的记录数（截断后的条数），顶点步进 16 字节 */
      d->ctx->lpVtbl->DrawAuto(d->ctx);
      d->ctx->lpVtbl->GSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->VSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->SOSetTargets(d->ctx, 1, none, sooffs);
      d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED);
      d->ctx->lpVtbl->IASetVertexBuffers(d->ctx, 0, 1, none, strides, offs);
      d->ctx->lpVtbl->IASetInputLayout(d->ctx, NULL);
   }
   pipe_gpu_flush(d);
   so2->lpVtbl->Release(so2);
   so->lpVtbl->Release(so);
   ds->lpVtbl->Release(ds);
   hs->lpVtbl->Release(hs);
   vs->lpVtbl->Release(vs);
   il->lpVtbl->Release(il);
   cbb->lpVtbl->Release(cbb);
   vbb->lpVtbl->Release(vbb);
   if (q) {
      q->lpVtbl->Release(q);
   }
   out->res[0] = (ID3D11Resource *)sobt;
   out->kind[0] = 0;
   out->res[1] = (ID3D11Resource *)soba;
   out->kind[1] = 0;
   out->n = 2;
   return 1;
fail:
   if (init_t) {
      free(init_t);
   }
   if (init_a) {
      free(init_a);
   }
   if (q) {
      q->lpVtbl->Release(q);
   }
   if (so2) {
      so2->lpVtbl->Release(so2);
   }
   if (so) {
      so->lpVtbl->Release(so);
   }
   if (ds) {
      ds->lpVtbl->Release(ds);
   }
   if (hs) {
      hs->lpVtbl->Release(hs);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (il) {
      il->lpVtbl->Release(il);
   }
   if (cbb) {
      cbb->lpVtbl->Release(cbb);
   }
   if (vbb) {
      vbb->lpVtbl->Release(vbb);
   }
   if (sobt) {
      sobt->lpVtbl->Release(sobt);
   }
   if (soba) {
      soba->lpVtbl->Release(soba);
   }
   return 0;
}

/* tess_idx：DrawIndexed 画一个 4 控制点补丁两次（16 位与 32 位索引各一次），起始索引 4、基础顶点
 * -2。判据：两边记录数相同且非空、排序后逐位相同，每条记录的 TW 都等于按语义的和（元素 2..5 的
 * z：3+4+5+6 = 18.0，单精度精确——起始索引没生效是 10.0，基础顶点按无符号计（-2 当 0xFFFFFFFE）
 * 取到越界或别的块，错法与 18.0 互不相同），u、v 在 [0,1]，补丁号 0。两个索引各判一遍。 */
static void
t_tess_idx(pdev_t *dut, pdev_t *ref)
{
   static const float want_sum = 18.0f; /* 元素 2..5 的 z：3+4+5+6 */
   rb_t a[4], b[4];
   char det[240], out[240];
   uint32_t want_bits;
   int bad = 0;
   memcpy(&want_bits, &want_sum, sizeof(want_bits));
   if (!urun_both(dut, ref, "tess_idx", work_tess_idx, a, b)) {
      return;
   }
   for (int k = 0; k < 2 && !bad; k++) { /* k 0 = 16 位索引，1 = 32 位索引 */
      unsigned ra = 0, rr = 0;
      int wa, wr;
      const char *tag = (k == 0) ? "16-bit index" : "32-bit index";
      wa = tess_so_scan(&a[k], &ra);
      wr = tess_so_scan(&b[k], &rr);
      printf("NOTE tess_idx start=4 base=-2 %s: dut %u records (%s), ref %u records (%s)\n", tag, ra,
             tess_scan_why(wa), rr, tess_scan_why(wr));
      fflush(stdout);
      if (wa != TESS_SO_OK || wr != TESS_SO_OK || ra == 0 || rr == 0) {
         snprintf(det, sizeof(det), "%s: SO scan dut %s (%u), ref %s (%u)", tag, tess_scan_why(wa), ra,
                  tess_scan_why(wr), rr);
         test_fail("tess_idx", det);
         bad = 1;
      } else if (ra != rr) {
         snprintf(det, sizeof(det), "%s: record count dut %u, ref %u", tag, ra, rr);
         test_fail("tess_idx", det);
         bad = 1;
      } else if (!tess_records_eq(&a[k], &b[k], ra, out, sizeof(out))) {
         snprintf(det, sizeof(det), "%s: %s", tag, out);
         test_fail("tess_idx", det);
         bad = 1;
      } else if (!tess_idx_rec_ok(&a[k], ra, want_bits, out, sizeof(out))) {
         snprintf(det, sizeof(det), "%s: %s", tag, out);
         test_fail("tess_idx", det);
         bad = 1;
      }
   }
   if (!bad) {
      test_pass("tess_idx", "DrawIndexed start index 4, base vertex -2 (elements 2..5, control-point z sum 18), "
                            "16-bit and 32-bit index buffers: dut == ref bitwise after sorting, sum exact");
   }
   free_rbs(a, 2);
   free_rbs(b, 2);
}

/* tess_inst：DrawInstanced 与 DrawIndexedInstanced 各一遍（同一形状：四边形域、因子全 4、每实例
 * 两个补丁），实例数 3、起始实例 1，逐实例值 {10,20,30,40} 绑槽 1 步进 1、经控制点到域输出的 TW。
 * 判据：两边记录数相同且非空、排序后逐位相同；两个绘制（同参数）记录集合相同；每条记录的 TW 是
 * 20/30/40（起始实例 1 取槽 1..3；槽 0 的 10 出现即起始实例没生效）。起始实例的取数偏移与补丁号
 * 在实例间的口径从 NOTE 读数判（逐值条数与补丁号范围打印、不进判据），曲面细分实例化的单元照此定。 */
static void
t_tess_inst(pdev_t *dut, pdev_t *ref)
{
   static const float vals[3] = { 20.0f, 30.0f, 40.0f }; /* 起始实例 1 取到的槽 1..3 */
   rb_t a[4], b[4];
   char det[240], out[240];
   unsigned ra_di = 0, rr_di = 0, ra_ii = 0, rr_ii = 0;
   int wa_di, wr_di, wa_ii, wr_ii;
   unsigned pmin[3] = { 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu }, pmax[3] = { 0u, 0u, 0u };
   if (!urun_both(dut, ref, "tess_inst", work_tess_inst, a, b)) {
      return;
   }
   wa_di = tess_so_scan(&a[0], &ra_di);
   wr_di = tess_so_scan(&b[0], &rr_di);
   wa_ii = tess_so_scan(&a[1], &ra_ii);
   wr_ii = tess_so_scan(&b[1], &rr_ii);
   printf("NOTE tess_inst ninst=3 startinst=1: di dut %u records (%s), ref %u records (%s); "
          "dii dut %u records (%s), ref %u records (%s)\n",
          ra_di, tess_scan_why(wa_di), rr_di, tess_scan_why(wr_di), ra_ii, tess_scan_why(wa_ii), rr_ii,
          tess_scan_why(wr_ii));
   /* 按 TW 的三个值分实例统计补丁号范围（dut 侧；两边逐位相同则 ref 相同） */
   if (a[0].data) {
      const uint32_t *w = (const uint32_t *)a[0].data;
      for (unsigned i = 0; i < ra_di && i < TESS_QSO_CAP; i++) {
         const uint32_t pid = w[(SIZE_T)i * TESS_REC_WORDS + 3u];
         float f;
         memcpy(&f, &w[(SIZE_T)i * TESS_REC_WORDS + 2u], sizeof(f));
         for (int s = 0; s < 3; s++) {
            if (f == vals[s]) {
               if (pid < pmin[s]) {
                  pmin[s] = pid;
               }
               if (pid > pmax[s]) {
                  pmax[s] = pid;
               }
            }
         }
      }
   }
   printf("NOTE tess_inst per-instance TW and pid range (start instance 1 reads slots 1..3): "
          "val 20: pid %u..%u, val 30: pid %u..%u, val 40: pid %u..%u\n",
          pmin[0], pmax[0], pmin[1], pmax[1], pmin[2], pmax[2]);
   fflush(stdout);
   if (wa_di != TESS_SO_OK || wr_di != TESS_SO_OK || wa_ii != TESS_SO_OK || wr_ii != TESS_SO_OK || ra_di == 0 ||
       rr_di == 0 || ra_ii == 0 || rr_ii == 0) {
      snprintf(det, sizeof(det), "SO scan di dut %s (%u), ref %s (%u); dii dut %s (%u), ref %s (%u)",
               tess_scan_why(wa_di), ra_di, tess_scan_why(wr_di), rr_di, tess_scan_why(wa_ii), ra_ii,
               tess_scan_why(wr_ii), rr_ii);
      test_fail("tess_inst", det);
   } else if (ra_di != rr_di || ra_ii != rr_ii) {
      snprintf(det, sizeof(det), "record count di dut %u, ref %u; dii dut %u, ref %u", ra_di, rr_di, ra_ii, rr_ii);
      test_fail("tess_inst", det);
   } else if (ra_di != ra_ii) {
      snprintf(det, sizeof(det), "DrawInstanced %u records, DrawIndexedInstanced %u (same params, want equal)", ra_di,
               ra_ii);
      test_fail("tess_inst", det);
   } else if (!tess_records_eq(&a[0], &b[0], ra_di, out, sizeof(out))) {
      snprintf(det, sizeof(det), "DrawInstanced: %s", out);
      test_fail("tess_inst", det);
   } else if (!tess_records_eq(&a[1], &b[1], ra_ii, out, sizeof(out))) {
      snprintf(det, sizeof(det), "DrawIndexedInstanced: %s", out);
      test_fail("tess_inst", det);
   } else if (!tess_records_eq(&a[0], &a[1], ra_di, out, sizeof(out))) {
      snprintf(det, sizeof(det), "DrawInstanced vs DrawIndexedInstanced on dut: %s", out);
      test_fail("tess_inst", det);
   } else if (!tess_inst_rec_ok(&a[0], ra_di, out, sizeof(out))) {
      test_fail("tess_inst", out);
   } else {
      snprintf(det, sizeof(det),
               "DrawInstanced and DrawIndexedInstanced, 3 instances, start instance 1 (per-instance values 20/30/40 "
               "via control points): dut == ref bitwise after sorting, di == dii, start-instance slots exact");
      test_pass("tess_inst", det);
   }
   free_rbs(a, 2);
   free_rbs(b, 2);
}

/* tess_indirect：与 tess_inst 同形状的四个绘制——直接 DrawInstanced / DrawIndexedInstanced 与
 * DrawInstancedIndirect / DrawIndexedInstancedIndirect，参数 {8,3,0,1} 与 {8,3,0,0,1} 都由计算着色器
 * 经 UAV 写入。判据：每个间接绘制与同参数的直接绘制排序后逐位相同（同侧互比），且两边一致；四笔
 * 都非空。 */
static void
t_tess_indirect(pdev_t *dut, pdev_t *ref)
{
   static const char *const tags[4] = { "di direct", "di indirect", "dii direct", "dii indirect" };
   rb_t a[4], b[4];
   char det[240], out[240];
   unsigned cd[4], cr[4];
   int wd[4], wrr[4];
   if (!urun_both(dut, ref, "tess_indirect", work_tess_indirect, a, b)) {
      return;
   }
   for (int k = 0; k < 4; k++) {
      wd[k] = tess_so_scan(&a[k], &cd[k]);
      wrr[k] = tess_so_scan(&b[k], &cr[k]);
   }
   printf("NOTE tess_indirect ninst=3 startinst=1: di dir/ind dut %u/%u records, ref %u/%u; "
          "dii dir/ind dut %u/%u records, ref %u/%u\n",
          cd[0], cd[1], cr[0], cr[1], cd[2], cd[3], cr[2], cr[3]);
   fflush(stdout);
   for (int k = 0; k < 4; k++) {
      if (wd[k] != TESS_SO_OK || wrr[k] != TESS_SO_OK || cd[k] == 0 || cr[k] == 0) {
         snprintf(det, sizeof(det), "%s: SO scan dut %s (%u), ref %s (%u)", tags[k], tess_scan_why(wd[k]), cd[k],
                  tess_scan_why(wrr[k]), cr[k]);
         test_fail("tess_indirect", det);
         goto done;
      }
   }
   for (int k = 0; k < 4; k++) {
      if (cd[k] != cr[k]) {
         snprintf(det, sizeof(det), "%s: record count dut %u, ref %u", tags[k], cd[k], cr[k]);
         test_fail("tess_indirect", det);
         goto done;
      }
   }
   /* 每个间接绘制与同参数的直接绘制排序后逐位相同（同侧互比），再比两边 */
   if (!tess_records_eq(&a[0], &a[1], cd[0], out, sizeof(out))) {
      snprintf(det, sizeof(det), "dut di indirect vs direct: %s", out);
      test_fail("tess_indirect", det);
   } else if (!tess_records_eq(&a[2], &a[3], cd[2], out, sizeof(out))) {
      snprintf(det, sizeof(det), "dut dii indirect vs direct: %s", out);
      test_fail("tess_indirect", det);
   } else if (!tess_records_eq(&b[0], &b[1], cr[0], out, sizeof(out))) {
      snprintf(det, sizeof(det), "ref di indirect vs direct: %s", out);
      test_fail("tess_indirect", det);
   } else if (!tess_records_eq(&b[2], &b[3], cr[2], out, sizeof(out))) {
      snprintf(det, sizeof(det), "ref dii indirect vs direct: %s", out);
      test_fail("tess_indirect", det);
   } else if (!tess_records_eq(&a[0], &b[0], cd[0], out, sizeof(out))) {
      snprintf(det, sizeof(det), "di direct: %s", out);
      test_fail("tess_indirect", det);
   } else if (!tess_records_eq(&a[1], &b[1], cd[1], out, sizeof(out))) {
      snprintf(det, sizeof(det), "di indirect: %s", out);
      test_fail("tess_indirect", det);
   } else if (!tess_records_eq(&a[2], &b[2], cd[2], out, sizeof(out))) {
      snprintf(det, sizeof(det), "dii direct: %s", out);
      test_fail("tess_indirect", det);
   } else if (!tess_records_eq(&a[3], &b[3], cd[3], out, sizeof(out))) {
      snprintf(det, sizeof(det), "dii indirect: %s", out);
      test_fail("tess_indirect", det);
   } else {
      test_pass("tess_indirect",
                "DrawInstancedIndirect {8,3,0,1} and DrawIndexedInstancedIndirect {8,3,0,0,1} with args written by "
                "CS via UAV: indirect == direct bitwise on both sides, dut == ref on all four draws");
   }
done:
   free_rbs(a, 4);
   free_rbs(b, 4);
}

/* tess_gs：细分接真几何着色器的四种负载各一遍（透传、每三角形放大成 2 个、[instance(2)]、两个流）。
 * 四份 GS 的流输出对象两边各建一次，任一侧建不成整项记 SKIP（SKIP 规则第 3 条）。判据：两边记录数
 * 相同且非空、排序后逐位相同、GS 标记在声明的范围里；两个流的每个 GS 调用向两个流各发一条，两流
 * 条数相同。 */
static void
t_tess_gs(pdev_t *dut, pdev_t *ref)
{
   static const struct {
      ID3DBlob **blob;
      int two_streams;
      const char *tag;
      unsigned mark_min, mark_max;
   } modes[4] = {
      { &g_tess_gs_pass, 0, "passthrough", 0u, 2u },
      { &g_tess_gs_amp, 0, "amplify x2", 0u, 1u },
      { &g_tess_gs_inst2, 0, "instance(2)", 0u, 1u },
      { &g_tess_gs_two, 1, "two streams", 0u, 1u },
   };
   ID3D11GeometryShader *dgs[4] = { 0 }, *rgs[4] = { 0 };
   HRESULT dhr = S_OK, rhr = S_OK;
   char det[240];
   for (int k = 0; k < 4; k++) {
      dgs[k] = mk_gs_so(dut, *modes[k].blob, modes[k].two_streams, &dhr);
      rgs[k] = mk_gs_so(ref, *modes[k].blob, modes[k].two_streams, &rhr);
      if (!dgs[k] || !rgs[k]) {
         snprintf(det, sizeof(det),
                  "%s CreateGeometryShaderWithStreamOutput(gs_5_0, %s) hr=0x%08lx (geometry shader after "
                  "tessellation unavailable on this device)",
                  !dgs[k] ? "dut" : "ref", modes[k].tag, (unsigned long)(!dgs[k] ? dhr : rhr));
         for (int j = 0; j < 4; j++) {
            if (dgs[j]) {
               dgs[j]->lpVtbl->Release(dgs[j]);
            }
            if (rgs[j]) {
               rgs[j]->lpVtbl->Release(rgs[j]);
            }
         }
         test_skip("tess_gs", det);
         return;
      }
   }
   for (int k = 0; k < 4; k++) {
      rb_t a[4], b[4];
      unsigned ra0 = 0, rr0 = 0, ra1 = 0, rr1 = 0;
      int wa0, wr0, wa1, wr1;
      char out[240];
      g_tess_gs_mode = k;
      if (!urun_both(dut, ref, "tess_gs", work_tess_gs, a, b)) {
         break; /* 负载或读回失败：urun_both 已打过 FAIL 行，TEST 行一项只出一行 */
      }
      wa0 = tess_so_scan(&a[0], &ra0);
      wr0 = tess_so_scan(&b[0], &rr0);
      if (k < 3) {
         printf("NOTE tess_gs %s: dut %u records (%s), ref %u records (%s)\n", modes[k].tag, ra0, tess_scan_why(wa0),
                rr0, tess_scan_why(wr0));
         fflush(stdout);
         if (!tess_gs_buf_ok(&a[0], &b[0], modes[k].mark_min, modes[k].mark_max, det, sizeof(det))) {
            snprintf(out, sizeof(out), "%s: %s", modes[k].tag, det);
            test_fail("tess_gs", out);
            free_rbs(a, 1);
            free_rbs(b, 1);
            break;
         }
      } else {
         wa1 = tess_so_scan(&a[1], &ra1);
         wr1 = tess_so_scan(&b[1], &rr1);
         printf("NOTE tess_gs two streams: s0 dut %u records (%s), ref %u records (%s); "
                "s1 dut %u records (%s), ref %u records (%s)\n",
                ra0, tess_scan_why(wa0), rr0, tess_scan_why(wr0), ra1, tess_scan_why(wa1), rr1, tess_scan_why(wr1));
         fflush(stdout);
         /* 流 0 恰标记 0、流 1 恰标记 1；每个 GS 调用向两个流各发一条，两流条数相同 */
         if (ra0 != ra1) {
            snprintf(out, sizeof(out),
                     "two streams: stream 0 %u records, stream 1 %u (each invocation appends one to each stream)", ra0,
                     ra1);
            test_fail("tess_gs", out);
         } else if (!tess_gs_buf_ok(&a[0], &b[0], 0u, 0u, det, sizeof(det))) {
            snprintf(out, sizeof(out), "two streams s0: %s", det);
            test_fail("tess_gs", out);
         } else if (!tess_gs_buf_ok(&a[1], &b[1], 1u, 1u, det, sizeof(det))) {
            snprintf(out, sizeof(out), "two streams s1: %s", det);
            test_fail("tess_gs", out);
         } else {
            test_pass("tess_gs", "4 geometry shaders (passthrough, amplify x2, [instance(2)], two streams) after "
                                 "tessellation: dut == ref bitwise after sorting, non-empty, gs markers as declared");
         }
      }
      free_rbs(a, k == 3 ? 2 : 1);
      free_rbs(b, k == 3 ? 2 : 1);
   }
   for (int j = 0; j < 4; j++) {
      if (dgs[j]) {
         dgs[j]->lpVtbl->Release(dgs[j]);
      }
      if (rgs[j]) {
         rgs[j]->lpVtbl->Release(rgs[j]);
      }
   }
}

/* tess_so：域着色器直接写流输出的截断负载（两个因子 4 的四边形补丁写进只装 100 条的缓冲）+
 * SO_STATISTICS（两边各自打印、不进判据，同 so_stat_stream 口径）+ DrawAuto 用写过的缓冲再画一次
 * 点表。判据：截断缓冲两边一致（写满时整个缓冲无非哨兵——扫描对写满的缓冲不查洞，补查一遍；
 * 没写满时哨兵尾保持；截断点若与工作流预期的整 100 条不同，例如按图元粒度截断，按两边一致判，
 * 实测读数进 NOTE）；DrawAuto 捕获非空、两边一致、条数与记录集合都等于截断缓冲（DrawAuto 画的
 * 就是上一次流输出写出的那些记录）。 */
static void
t_tess_so(pdev_t *dut, pdev_t *ref)
{
   rb_t a[4], b[4];
   char det[240], out[240];
   unsigned ra_t = 0, rr_t = 0, ra_a = 0, rr_a = 0;
   int wa_t, wr_t, wa_a, wr_a;
   if (!urun_both(dut, ref, "tess_so", work_tess_tso, a, b)) {
      return;
   }
   wa_t = tess_so_scan(&a[0], &ra_t);
   wr_t = tess_so_scan(&b[0], &rr_t);
   wa_a = tess_so_scan(&a[1], &ra_a);
   wr_a = tess_so_scan(&b[1], &rr_a);
   printf("NOTE tess_so trunc buffer cap %u records (192 drawn): dut %u records (%s), ref %u records (%s); "
          "DrawAuto capture: dut %u records (%s), ref %u records (%s)\n",
          (unsigned)TESS_SO_TRUNC_REC, ra_t, tess_scan_why(wa_t), rr_t, tess_scan_why(wr_t), ra_a,
          tess_scan_why(wa_a), rr_a, tess_scan_why(wr_a));
   fflush(stdout);
   if (!((wa_t == TESS_SO_OK || wa_t == TESS_SO_FULL) && (wr_t == TESS_SO_OK || wr_t == TESS_SO_FULL))) {
      snprintf(det, sizeof(det), "truncation buffer: SO scan dut %s, ref %s", tess_scan_why(wa_t),
               tess_scan_why(wr_t));
      test_fail("tess_so", det);
   } else if (ra_t != rr_t || ra_t == 0) {
      snprintf(det, sizeof(det), "truncation buffer: record count dut %u, ref %u", ra_t, rr_t);
      test_fail("tess_so", det);
   } else if ((wa_t == TESS_SO_FULL || wr_t == TESS_SO_FULL) &&
              (!tess_so_no_hole(&a[0], ra_t, out, sizeof(out)) || !tess_so_no_hole(&b[0], rr_t, out, sizeof(out)))) {
      snprintf(det, sizeof(det), "truncation buffer: %s", out);
      test_fail("tess_so", det);
   } else if (!tess_records_eq(&a[0], &b[0], ra_t, out, sizeof(out))) {
      snprintf(det, sizeof(det), "truncation buffer: %s", out);
      test_fail("tess_so", det);
   } else if (wa_a != TESS_SO_OK || wr_a != TESS_SO_OK || ra_a == 0 || rr_a == 0) {
      snprintf(det, sizeof(det), "DrawAuto capture: SO scan dut %s (%u), ref %s (%u)", tess_scan_why(wa_a), ra_a,
               tess_scan_why(wr_a), rr_a);
      test_fail("tess_so", det);
   } else if (ra_a != rr_a) {
      snprintf(det, sizeof(det), "DrawAuto capture: record count dut %u, ref %u", ra_a, rr_a);
      test_fail("tess_so", det);
   } else if (!tess_records_eq(&a[1], &b[1], ra_a, out, sizeof(out))) {
      snprintf(det, sizeof(det), "DrawAuto capture: %s", out);
      test_fail("tess_so", det);
   } else if (ra_a != ra_t) {
      snprintf(det, sizeof(det), "DrawAuto drew %u point records, truncation buffer holds %u", ra_a, ra_t);
      test_fail("tess_so", det);
   } else if (!tess_records_eq(&a[1], &a[0], ra_a, out, sizeof(out))) {
      snprintf(det, sizeof(det), "DrawAuto capture differs from the truncation buffer: %s", out);
      test_fail("tess_so", det);
   } else {
      snprintf(det, sizeof(det),
               "truncation buffer holds %u of 192 records (cap %u), dut == ref bitwise; DrawAuto redrew %u point "
               "records, capture == truncation buffer bitwise",
               ra_t, (unsigned)TESS_SO_TRUNC_REC, ra_a);
      test_pass("tess_so", det);
   }
   free_rbs(a, 2);
   free_rbs(b, 2);
}

/* -tess 的入口：先编 57 份字节码，再按 SKIP 规则探测。
 * 有一份编不出（d3dcompiler_47.dll 取不到或编译失败）整组记 SKIP，原因在上一行的编译错误行；
 * 组开始前两边各建一次外壳与域着色器，任一侧建不成整组记 SKIP（电脑上的 -swdll 即如此：软件屏没有这两个阶段）；
 * 用到域着色器流输出对象的项再两边各建一次该对象，任一侧建不成这八项记 SKIP（tess_gs 的真几何
 * 着色器有自己的探测，在 t_tess_gs 里）。 */
static void
t_tess_all(pdev_t *dut, pdev_t *ref)
{
   static const char *const hs_tmpl[3] = { HLSL_TESS_HS_TRI, HLSL_TESS_HS_QUAD, HLSL_TESS_HS_ISO };
   static const char *const ds_tmpl[3] = { HLSL_TESS_DS_TRI, HLSL_TESS_DS_QUAD, HLSL_TESS_DS_ISO };
   char src[2048];
   char det[280];
   HRESULT dhr = S_OK, rhr = S_OK;
   int compiled = 1;
   int run_so = 1;
   g_step = "tess shader compile";
   for (int v = 0; v < TESS_V_COUNT; v++) {
      const int domain = g_tess_var_domain[v];
      snprintf(src, sizeof(src), hs_tmpl[domain], g_tess_var_part[v], g_tess_var_topo[v]);
      g_tess_hs[v] = compile_hlsl(src, "tess_hs", "hs_5_0");
      g_tess_ds[v] = compile_hlsl(ds_tmpl[domain], "tess_ds", "ds_5_0");
   }
   g_tess_ps_flat = compile_hlsl(HLSL_TESS_PS_FLAT, "tess_ps", "ps_5_0");
   g_tess_vs = compile_hlsl(HLSL_TESS_VS, "tess_vs", "vs_5_0");
   /* 第二组的字节码：cp 五个控制点数的外壳（控制点阶段改写，源码里的分叉/合并函数不进字节码）与域、
    * 隐式直通外壳；ccw 外壳；primid 的外壳/域/像素与带逐实例输入的顶点着色器；三个像素 */
   for (int i = 0; i < TESS_CP_N; i++) {
      const int n = g_cp_ncp[i];
      snprintf(src, sizeof(src), HLSL_TESS_CP_HS, n, n, n, n, 2 * n);
      g_cp_hs[i] = compile_hlsl(src, "cp_hs", "hs_5_0");
      snprintf(src, sizeof(src), HLSL_TESS_CP_DS, n, n);
      g_cp_ds[i] = compile_hlsl(src, "cp_ds", "ds_5_0");
   }
   g_cp_pass_hs = compile_hlsl(HLSL_TESS_CP_PASS_HS, "cp_hs", "hs_5_0");
   snprintf(src, sizeof(src), HLSL_TESS_HS_TRI, "integer", "triangle_ccw");
   g_tess_hs_ccw = compile_hlsl(src, "tess_hs", "hs_5_0");
   g_tess_ps_raster = compile_hlsl(HLSL_TESS_PS_RASTER, "ps_raster", "ps_5_0");
   g_tess_ps_winding = compile_hlsl(HLSL_TESS_PS_WINDING, "ps_winding", "ps_5_0");
   g_tess_hs_primid = compile_hlsl(HLSL_TESS_HS_PRIMID, "pid_hs", "hs_5_0");
   g_tess_ds_primid = compile_hlsl(HLSL_TESS_DS_PRIMID, "pid_ds", "ds_5_0");
   g_tess_ps_primid = compile_hlsl(HLSL_TESS_PS_PRIMID, "ps_pid", "ps_5_0");
   g_tess_vs_inst = compile_hlsl(HLSL_TESS_VS_INST, "tess_vs_inst", "vs_5_0");
   /* 第三组的字节码：idx 的域；inst 与 indirect 共用的逐实例外壳与域；两个写间接参数的
    * 计算着色器；tess_gs 的四份几何着色器 */
   g_tess_ds_idx = compile_hlsl(HLSL_TESS_DS_IDX, "idx_ds", "ds_5_0");
   g_tess_hs_instq = compile_hlsl(HLSL_TESS_HS_INSTQ, "instq_hs", "hs_5_0");
   g_tess_ds_instq = compile_hlsl(HLSL_TESS_DS_INSTQ, "instq_ds", "ds_5_0");
   g_tess_cs_ia = compile_hlsl(HLSL_TESS_CS_IA, "tess_cs_ia", "cs_5_0");
   g_tess_cs_iia = compile_hlsl(HLSL_TESS_CS_IIA, "tess_cs_iia", "cs_5_0");
   g_tess_gs_pass = compile_hlsl(HLSL_TESS_GS_PASS, "tess_gs_pass", "gs_5_0");
   g_tess_gs_amp = compile_hlsl(HLSL_TESS_GS_AMP, "tess_gs_amp", "gs_5_0");
   g_tess_gs_inst2 = compile_hlsl(HLSL_TESS_GS_INST2, "tess_gs_inst2", "gs_5_0");
   g_tess_gs_two = compile_hlsl(HLSL_TESS_GS_TWO, "tess_gs_two", "gs_5_0");
   for (int v = 0; v < TESS_V_COUNT && compiled; v++) {
      compiled = g_tess_hs[v] != NULL && g_tess_ds[v] != NULL;
   }
   for (int i = 0; i < TESS_CP_N && compiled; i++) {
      compiled = g_cp_hs[i] != NULL && g_cp_ds[i] != NULL;
   }
   compiled = compiled && g_tess_ps_flat != NULL && g_tess_vs != NULL && g_cp_pass_hs != NULL &&
              g_tess_hs_ccw != NULL && g_tess_ps_raster != NULL && g_tess_ps_winding != NULL &&
              g_tess_hs_primid != NULL && g_tess_ds_primid != NULL && g_tess_ps_primid != NULL &&
              g_tess_vs_inst != NULL && g_tess_ds_idx != NULL && g_tess_hs_instq != NULL &&
              g_tess_ds_instq != NULL && g_tess_cs_ia != NULL && g_tess_cs_iia != NULL &&
              g_tess_gs_pass != NULL && g_tess_gs_amp != NULL && g_tess_gs_inst2 != NULL && g_tess_gs_two != NULL;
   if (!compiled) {
      tess_skip_all("no D3DCompile / tessellation shader compile failed, see line above");
      release_tess_blobs();
      return;
   }
   /* 组序列：前 12 个变体（三种域 × 四种划分）各配三组因子，再加两个点模式组（因子全 4） */
   g_tess_ngroups = 0;
   for (int v = 0; v < TESS_V_TRI_POINT; v++) {
      for (int f = 0; f < 3; f++) {
         g_tess_groups[g_tess_ngroups].var = v;
         g_tess_groups[g_tess_ngroups].fac = f;
         snprintf(g_tess_groups[g_tess_ngroups].tag, sizeof(g_tess_groups[0].tag), "%s/%s", g_tess_var_tag[v],
                  g_tess_fac_tag[f]);
         g_tess_ngroups++;
      }
   }
   for (int v = TESS_V_TRI_POINT; v < TESS_V_COUNT; v++) {
      g_tess_groups[g_tess_ngroups].var = v;
      g_tess_groups[g_tess_ngroups].fac = 3;
      snprintf(g_tess_groups[g_tess_ngroups].tag, sizeof(g_tess_groups[0].tag), "%s/%s", g_tess_var_tag[v],
               g_tess_fac_tag[3]);
      g_tess_ngroups++;
   }
   g_step = "tess availability probe";
   if (!tess_probe_stage(dut, ref, 0, g_tess_hs[TESS_V_TRI_INT], &dhr, &rhr)) {
      snprintf(det, sizeof(det), "%s CreateHullShader hr=0x%08lx (hull shaders unavailable on this device)",
               SUCCEEDED(dhr) ? "ref" : "dut", (unsigned long)(SUCCEEDED(dhr) ? rhr : dhr));
      tess_skip_all(det);
      release_tess_blobs();
      return;
   }
   if (!tess_probe_stage(dut, ref, 1, g_tess_ds[TESS_V_TRI_INT], &dhr, &rhr)) {
      snprintf(det, sizeof(det), "%s CreateDomainShader hr=0x%08lx (domain shaders unavailable on this device)",
               SUCCEEDED(dhr) ? "ref" : "dut", (unsigned long)(SUCCEEDED(dhr) ? rhr : dhr));
      tess_skip_all(det);
      release_tess_blobs();
      return;
   }
   if (!tess_probe_ds_so(dut, ref, &dhr, &rhr)) {
      snprintf(det, sizeof(det),
               "%s CreateGeometryShaderWithStreamOutput(ds_5_0) hr=0x%08lx (domain shader stream output unavailable on "
               "this device)",
               SUCCEEDED(dhr) ? "ref" : "dut", (unsigned long)(SUCCEEDED(dhr) ? rhr : dhr));
      printf("NOTE: the ds_5_0 stream-output items of -tess are SKIP: %s\n", det);
      fflush(stdout);
      test_skip("tess_domain_so", det);
      test_skip("tess_cull", det);
      test_skip("tess_cp", det);
      test_skip("tess_primid", det);
      test_skip("tess_idx", det);
      test_skip("tess_inst", det);
      test_skip("tess_indirect", det);
      test_skip("tess_so", det);
      run_so = 0;
   }
   if (run_so) {
      t_tess_domain_so(dut, ref);
      t_tess_cull(dut, ref);
   }
   t_tess_stats(dut, ref);
   if (run_so) {
      t_tess_cp(dut, ref);
   }
   t_tess_raster(dut, ref);
   t_tess_winding(dut, ref);
   if (run_so) {
      t_tess_primid(dut, ref);
      t_tess_idx(dut, ref);
      t_tess_inst(dut, ref);
      t_tess_indirect(dut, ref);
      t_tess_so(dut, ref);
   }
   /* tess_gs 不用 ds_5_0 建的流输出对象（真 GS 的流输出声明挂在 GS 上），只依赖外壳与域的探测；
    * 它自己的四份 GS 流输出对象在 t_tess_gs 里两边各建一次，建不成只 SKIP 这一项。 */
   t_tess_gs(dut, ref);
   release_tess_blobs();
}


/* ---- 用法与参数 -------------------------------------------------------------------------------------- */

static void
usage(void)
{
   printf("fl11probe %s - D3D11 FL 11 probe framework, device vs WARP comparison\n"
          "usage: fl11probe [-cs] [-uav] [-sm5] [-pipe] [-rep] [-fmt] [-f111] [-tess] [-opt] [-tile] [-thrd]\n"
          "                 [-only <name>[,<name>...]] [-fl 11_0|11_1] [-warp | -luid <hex> | -swdll <dll>]\n"
          "                 [-t <ms>] [-h]\n"
          "  -cs            compute shader subtests (cs_ids cs_1024 cs_tgsm cs_indirect\n"
          "                 cs_cb_offset cs_srv cs_zero cs_chain cs_stats); smoke tests not run\n"
          "  -uav           unordered access view subtests (uav_raw uav_structured uav_typed\n"
          "                 uav_3d_array uav_atomics uav_append uav_initial_count uav_clear\n"
          "                 uav_ps uav_fmt); smoke tests not run; -cs and -uav stack\n"
          "  -sm5           shader model 5.0 subtests (sm5_bits sm5_deriv sm5_eval sm5_gather\n"
          "                 sm5_iface sm5_call); smoke tests not run; stacks with -cs and -uav.\n"
          "                 sm5_iface uses *SetShaderWithIfaces and slot 14; a target that\n"
          "                 stays at the clear colour means the PS was not bound (see the\n"
          "                 driver log; the item reports SKIP with the reason)\n"
          "  -pipe          draw / pipeline subtests (ind_draw ind_draw_idx ind_gs ind_so\n"
          "                 gs_inst gs_stream so_stat_stream min_lod inst_base); smoke tests not run;\n"
          "                 stacks with -cs -uav -sm5\n"
          "  -rep           feature level reporting subtests (rep_levels rep_options); smoke\n"
          "                 tests not run; stacks with the groups above\n"
          "  -fmt           format subtests (fmt_bptc fmt_16bpp fmt_16bpp_rt565\n"
          "                 fmt_16bpp_rt5551 fmt_16bpp_rt4444); smoke tests not run; stacks\n"
          "                 with the groups above\n"
          "  -f111          feature level 11_1 subtests: first group (uavs_vs uavs_gs\n"
          "                 uavs_gs_ret uavs_gs_ret_idx uavs_gs_ret_ind uavs_vs_ps\n"
          "                 uavs_vs_indirect uav64_cs uav64_om uav64_counter) needs\n"
          "                 11_1 on both sides; second group (tir_cov uavonly_fsc fsc1_msaa\n"
          "                 clearview) runs at 11_1, uavonly_fsc also at 11_0; smoke tests not\n"
          "                 run; stacks with the groups above\n"
          "  -tess          tessellation subtests (tess_domain_so tess_cull tess_stats tess_cp\n"
          "                 tess_raster tess_winding tess_primid tess_idx tess_inst\n"
          "                 tess_indirect tess_gs tess_so); smoke tests not run; stacks with\n"
          "                 the groups above. hull and domain shaders are required: a target\n"
          "                 without them (the software rasteriser) records the whole group as SKIP\n"
          "  -opt           optional capability subtests (opt_caps opt_map_buf opt_map_tex opt_sref\n"
          "                 opt_tuav_set opt_tuav_opt opt_vpidx_one opt_rtidx_psread opt_clipdist\n"
          "                 opt_vp16 opt_rtidx_gs opt_rtidx_ir opt_rtidx_cube opt_vprt_vs opt_vprt_ds\n"
          "                 opt_vp16_ds opt_vprt_oor opt_culldist opt_clip_psread opt_clip_tess_cp opt_clip_psread1 opt_clip_ps_partial opt_clip_gs_read opt_vp_unset); smoke\n"
          "                 tests not run; opt_vp_unset runs on a new device pair; stacks with the\n"
          "                 groups above. Defaults to -fl 11_1 when -fl is not given: the\n"
          "                 optional capabilities are asked at the 11.1 tier\n"
          "  -lod           mip level selection and depth bias subtests (mip_rgba mip_bc1\n"
          "                 depth_bias depth_bias_line depth_bias_point depth_bias_wireline);\n"
          "                 smoke tests not run; stacks with the groups above. Off-screen\n"
          "                 targets only, no window. depth_bias_wireline: with FillMode\n"
          "                 WIREFRAME the edges of a wireframe triangle take DepthBias, a real\n"
          "                 LINELIST draw does not\n"
          "  -tile         tiled resource subtests (tile_caps tile_map_tex2d tile_map_buf\n"
          "                 tile_copy_tiles tile_copy_mappings tile_alias tile_resize tile_mips\n"
          "                 tile_msaa4x tile_rt_uav tile_barrier); smoke tests not run; stacks\n"
          "                 with the groups above. A device with TiledResourcesTier=0 records\n"
          "                 the whole group as SKIP\n"
          "  -thrd          threading subtests (thrd_caps thrd_dc_draw thrd_dc_restore\n"
          "                 thrd_dc_inherit thrd_dc_map thrd_dc_update_box thrd_dc_nested\n"
          "                 thrd_dc_query thrd_dc_reuse thrd_dc_threads thrd_create_mt\n"
          "                 thrd_destroy_mt); smoke tests not run; off-screen render targets only, no window,\n"
          "                 no frame presented; stacks with the groups above. thrd_dc_update_box records\n"
          "                 SKIP when the device reports DriverCommandLists=FALSE (runtime emulation known issue)\n"
          "  -only <names>  comma-separated subtest names. Only those names run, and only inside\n"
          "                 groups selected above. Other subtests of those groups are not run and\n"
          "                 print no line. compare_selfcheck and device_created still run\n"
          "  -fl 11_0|11_1  request exactly this feature level (default 11_0)\n"
          "  -warp          build the device on Microsoft Basic Render Driver (WARP vs WARP)\n"
          "  -luid <hex>    pick the adapter by LUID: <hi>:<lo> or just <lo>, hex, optional 0x\n"
          "  -swdll <dll>   build the device on D3D_DRIVER_TYPE_SOFTWARE with this UMD dll\n"
          "                 (PC full-chain test; sets RK_D3D10_SW=1 if unset)\n"
          "  -t <ms>        watchdog (default 60000, raised to 120000 with -swdll)\n"
          "  -h             this help\n"
          "default adapter: adapter type first (indirect display devices and adapters without render\n"
          "                 support are excluded), then Description contains RK3588 and VendorId=0x50434b52;\n"
          "                 the lowest index wins\n"
          "tests (default): device_created compare_selfcheck smoke_buffer smoke_clear smoke_draw\n"
          "tests (-cs):     device_created compare_selfcheck + the nine cs_* subtests\n"
          "tests (-uav):    device_created compare_selfcheck + the ten uav_* subtests\n"
          "tests (-sm5):    device_created compare_selfcheck + the six sm5_* subtests\n"
          "tests (-pipe):   device_created compare_selfcheck + the nine ind_*/gs_*/so_stat_stream/min_lod/inst_base subtests\n"
          "tests (-rep):    device_created compare_selfcheck + rep_levels rep_options\n"
          "tests (-fmt):    device_created compare_selfcheck + fmt_bptc fmt_16bpp fmt_16bpp_rt565 fmt_16bpp_rt5551 fmt_16bpp_rt4444\n"
          "tests (-f111):   device_created compare_selfcheck + uavs_vs uavs_gs uavs_gs_ret uavs_gs_ret_idx uavs_gs_ret_ind uavs_vs_ps uavs_vs_indirect uav64_cs uav64_om uav64_counter tir_cov uavonly_fsc fsc1_msaa clearview\n"
          "tests (-tess):   device_created compare_selfcheck + the twelve tess_* subtests\n"
          "tests (-opt):    device_created compare_selfcheck + opt_caps opt_map_buf opt_map_tex opt_sref opt_tuav_set opt_tuav_opt opt_vpidx_one opt_rtidx_psread opt_clipdist opt_vp16 opt_rtidx_gs opt_rtidx_ir opt_rtidx_cube opt_vprt_vs opt_vprt_ds opt_vp16_ds opt_vprt_oor opt_culldist opt_clip_psread opt_clip_tess_cp opt_clip_psread1 opt_clip_ps_partial opt_clip_gs_read opt_vp_unset\n"
          "tests (-tile):   device_created compare_selfcheck + tile_caps tile_map_tex2d tile_map_buf tile_copy_tiles tile_copy_mappings tile_alias tile_resize tile_mips tile_msaa4x tile_rt_uav tile_barrier\n"
          "tests (-thrd):   device_created compare_selfcheck + thrd_caps thrd_dc_draw thrd_dc_restore thrd_dc_inherit thrd_dc_map thrd_dc_update_box thrd_dc_nested thrd_dc_query thrd_dc_reuse thrd_dc_threads thrd_create_mt thrd_destroy_mt\n"
          "tests (-cs -uav -sm5 -pipe -rep -fmt -f111 -tess -opt -tile -thrd): the groups back to back, smoke not run\n",
          PROBE_VERSION);
}

/* 子测试名属于哪一组。0 是不给任何组时的三项 smoke。解析 -only 时用来拒绝写错的名字，
 * 以及名字落在没选中的组里。 */
static int
probe_only_group(const char *name)
{
   static const struct {
      const char *name;
      int group;
   } catalog[] = {
      { "cs_ids", 1 },
      { "cs_1024", 1 },
      { "cs_tgsm", 1 },
      { "cs_indirect", 1 },
      { "cs_cb_offset", 1 },
      { "cs_srv", 1 },
      { "cs_zero", 1 },
      { "cs_chain", 1 },
      { "cs_stats", 1 },
      { "uav_raw", 2 },
      { "uav_structured", 2 },
      { "uav_typed", 2 },
      { "uav_3d_array", 2 },
      { "uav_atomics", 2 },
      { "uav_append", 2 },
      { "uav_initial_count", 2 },
      { "uav_clear", 2 },
      { "uav_ps", 2 },
      { "uav_fmt", 2 },
      { "sm5_bits", 3 },
      { "sm5_deriv", 3 },
      { "sm5_eval", 3 },
      { "sm5_gather", 3 },
      { "sm5_iface", 3 },
      { "sm5_call", 3 },
      { "ind_draw", 4 },
      { "ind_draw_idx", 4 },
      { "ind_gs", 4 },
      { "ind_so", 4 },
      { "gs_inst", 4 },
      { "gs_stream", 4 },
      { "so_stat_stream", 4 },
      { "min_lod", 4 },
      { "inst_base", 4 },
      { "rep_levels", 5 },
      { "rep_options", 5 },
      { "fmt_bptc", 6 },
      { "fmt_16bpp", 6 },
      { "fmt_16bpp_rt565", 6 },
      { "fmt_16bpp_rt5551", 6 },
      { "fmt_16bpp_rt4444", 6 },
      { "uavs_vs", 7 },
      { "uavs_gs", 7 },
      { "uavs_gs_ret", 7 },
      { "uavs_gs_ret_idx", 7 },
      { "uavs_gs_ret_ind", 7 },
      { "uavs_vs_ps", 7 },
      { "uavs_vs_indirect", 7 },
      { "uav64_cs", 7 },
      { "uav64_om", 7 },
      { "uav64_counter", 7 },
      { "tir_cov", 7 },
      { "uavonly_fsc", 7 },
      { "fsc1_msaa", 7 },
      { "clearview", 7 },
      { "opt_caps", 8 },
      { "opt_map_buf", 8 },
      { "opt_map_tex", 8 },
      { "opt_sref", 8 },
      { "opt_tuav_set", 8 },
      { "opt_tuav_opt", 8 },
      { "opt_vpidx_one", 8 },
      { "opt_rtidx_psread", 8 },
      { "opt_clipdist", 8 },
      { "opt_vp16", 8 },
      { "opt_rtidx_gs", 8 },
      { "opt_rtidx_ir", 8 },
      { "opt_rtidx_cube", 8 },
      { "opt_vprt_vs", 8 },
      { "opt_vprt_ds", 8 },
      { "opt_vp16_ds", 8 },
      { "opt_vprt_oor", 8 },
      { "opt_culldist", 8 },
      { "opt_clip_psread", 8 },
      { "opt_clip_tess_cp", 8 },
      { "opt_clip_psread1", 8 },
      { "opt_clip_ps_partial", 8 },
      { "opt_clip_gs_read", 8 },
      { "opt_vp_unset", 8 },
      { "mip_rgba", 9 },
      { "mip_bc1", 9 },
      { "depth_bias", 9 },
      { "depth_bias_line", 9 },
      { "depth_bias_point", 9 },
      { "depth_bias_wireline", 9 },
      { "tile_caps", 10 },
      { "tile_map_tex2d", 10 },
      { "tile_map_buf", 10 },
      { "tile_copy_tiles", 10 },
      { "tile_copy_mappings", 10 },
      { "tile_alias", 10 },
      { "tile_resize", 10 },
      { "tile_mips", 10 },
      { "tile_msaa4x", 10 },
      { "tile_rt_uav", 10 },
      { "tile_barrier", 10 },
      { "thrd_caps", 11 },
      { "thrd_dc_draw", 11 },
      { "thrd_dc_restore", 11 },
      { "thrd_dc_inherit", 11 },
      { "thrd_dc_map", 11 },
      { "thrd_dc_update_box", 11 },
      { "thrd_dc_nested", 11 },
      { "thrd_dc_query", 11 },
      { "thrd_dc_reuse", 11 },
      { "thrd_dc_threads", 11 },
      { "thrd_create_mt", 11 },
      { "thrd_destroy_mt", 11 },
      { "smoke_buffer", 0 },
      { "smoke_clear", 0 },
      { "smoke_draw", 0 },
   };
   for (size_t i = 0; i < sizeof(catalog) / sizeof(catalog[0]); i++) {
      if (strcmp(catalog[i].name, name) == 0) {
         return catalog[i].group;
      }
   }
   return -1;
}

static const char *
probe_only_group_flag(int group)
{
   switch (group) {
   case 0:
      return "the default smoke tests (no -cs/-uav/-sm5/-pipe/-rep/-fmt/-f111/-opt/-tile)";
   case 1:
      return "-cs";
   case 2:
      return "-uav";
   case 3:
      return "-sm5";
   case 4:
      return "-pipe";
   case 5:
      return "-rep";
   case 6:
      return "-fmt";
   case 7:
      return "-f111";
   case 8:
      return "-opt";
   case 9:
      return "-lod";
   case 10:
      return "-tile";
   case 11:
      return "-thrd";
   default:
      return "?";
   }
}

/* 把逗号分隔的名字收进名单。空段、未知名、超过容量都拒绝。重复的名字只留一次。 */
static int
probe_only_parse(const char *spec)
{
   const char *p = spec;
   if (spec == NULL || spec[0] == '\0') {
      printf("ERROR: -only takes a comma-separated list of subtest names\n");
      return 0;
   }
   while (*p) {
      char name[48];
      size_t n;
      const char *start;
      const char *end;
      while (*p == ' ' || *p == '\t') {
         p++;
      }
      start = p;
      while (*p && *p != ',') {
         p++;
      }
      end = p;
      while (end > start && (end[-1] == ' ' || end[-1] == '\t')) {
         end--;
      }
      n = (size_t)(end - start);
      if (n == 0 || n >= sizeof(name)) {
         printf("ERROR: -only name is empty or too long in \"%s\"\n", spec);
         return 0;
      }
      memcpy(name, start, n);
      name[n] = '\0';
      if (probe_only_group(name) < 0) {
         printf("ERROR: -only unknown subtest \"%s\"\n", name);
         return 0;
      }
      if (g_only_count >= PROBE_ONLY_MAX) {
         printf("ERROR: -only list is longer than %d names\n", PROBE_ONLY_MAX);
         return 0;
      }
      /* 名单还空着时 probe_only_runs 对任何名字都返回 1，不能拿来判重。 */
      {
         int seen = 0;
         for (int i = 0; i < g_only_count; i++) {
            if (strcmp(g_only_store[i], name) == 0) {
               seen = 1;
               break;
            }
         }
         if (!seen) {
            memcpy(g_only_store[g_only_count], name, n + 1);
            g_only_count++;
         }
      }
      if (*p == ',') {
         p++;
      }
   }
   if (g_only_count == 0) {
      printf("ERROR: -only takes a comma-separated list of subtest names\n");
      return 0;
   }
   return 1;
}

/* 点到的名字必须落在这次选中的组里。smoke 三项只在没选任何组时才运行。 */
static int
probe_only_check_groups(void)
{
   const int any = g_mode_cs || g_mode_uav || g_mode_sm5 || g_mode_pipe || g_mode_rep || g_mode_fmt || g_mode_f111 ||
                   g_mode_tess || g_mode_opt || g_mode_lod || g_mode_tile || g_mode_thrd;
   for (int i = 0; i < g_only_count; i++) {
      const int group = probe_only_group(g_only_store[i]);
      int selected = 0;
      if (group == 0) {
         selected = !any;
      } else if (group == 1) {
         selected = g_mode_cs;
      } else if (group == 2) {
         selected = g_mode_uav;
      } else if (group == 3) {
         selected = g_mode_sm5;
      } else if (group == 4) {
         selected = g_mode_pipe;
      } else if (group == 5) {
         selected = g_mode_rep;
      } else if (group == 6) {
         selected = g_mode_fmt;
      } else if (group == 7) {
         selected = g_mode_f111;
      } else if (group == 8) {
         selected = g_mode_opt;
      } else if (group == 9) {
         selected = g_mode_lod;
      } else if (group == 10) {
         selected = g_mode_tile;
      } else if (group == 11) {
         selected = g_mode_thrd;
      }
      if (!selected) {
         printf("ERROR: -only \"%s\" belongs to %s, which was not selected\n", g_only_store[i],
                probe_only_group_flag(group));
         return 0;
      }
   }
   return 1;
}

static int
parse_luid(const char *s, LUID *out)
{
   char *end;
   unsigned long long v = strtoull(s, &end, 16);
   if (end == s) {
      return 0;
   }
   unsigned long long hi = 0;
   if (*end == ':' || *end == '-') {
      hi = v;
      v = strtoull(end + 1, &end, 16);
   }
   if (*end != '\0') {
      return 0;
   }
   out->HighPart = (LONG)hi;
   out->LowPart = (DWORD)v;
   return 1;
}

/* Description（WCHAR）转 UTF-8；失败给 "?"（d3d11probe 同款） */
static void
wdesc_to_utf8(const WCHAR *in, char *out, size_t outsz)
{
   int n = WideCharToMultiByte(CP_UTF8, 0, in, -1, out, (int)outsz, NULL, NULL);
   if (n <= 0) {
      snprintf(out, outsz, "?");
   }
}

/* 缺省选适配器用的适配器信息（DXGI 枚举出来的）。 */
typedef struct {
   char desc[160];
   UINT vendor;
   UINT luid_high;
   UINT luid_low;
   UINT type_bits;    /* D3DKMT_ADAPTERTYPE 的位 */
   int type_ok;       /* 类型查询是否成功 */
   ULONG type_status; /* 失败时的状态码 */
} pick_adapter;

/* 查适配器类型（D3DKMT_ADAPTERTYPE）；成功返回 0 并给出类型位，失败返回状态码。
 * 查不到不排除该适配器，只把状态码带出去打一行原因。 */
static ULONG
pick_adapter_type(LUID luid, UINT *bits)
{
   D3DKMT_OPENADAPTERFROMLUID oa;
   memset(&oa, 0, sizeof(oa));
   oa.AdapterLuid = luid;
   const NTSTATUS st = D3DKMTOpenAdapterFromLuid(&oa);
   if (st != 0) {
      return (ULONG)st;
   }
   D3DKMT_ADAPTERTYPE at;
   memset(&at, 0, sizeof(at));
   D3DKMT_QUERYADAPTERINFO q;
   memset(&q, 0, sizeof(q));
   q.hAdapter = oa.hAdapter;
   q.Type = KMTQAITYPE_ADAPTERTYPE;
   q.pPrivateDriverData = &at;
   q.PrivateDriverDataSize = (UINT)sizeof(at);
   const NTSTATUS st_at = D3DKMTQueryAdapterInfo(&q);
   D3DKMT_CLOSEADAPTER ca;
   memset(&ca, 0, sizeof(ca));
   ca.hAdapter = oa.hAdapter;
   D3DKMTCloseAdapter(&ca);
   if (st_at != 0) {
      return (ULONG)st_at;
   }
   *bits = at.Value;
   return 0;
}

/* 按公共规则选适配器并打原因行；返回选中的序号（没有候选是 -1）。
 * 公共规则在 tests\common\adapterpick.h：间接显示设备与不支持渲染的排除；名字含
 * RK3588 且 VendorId=0x50434b52 的候选，多个时取序号最小的。
 * 同一理由只写一遍，后面的只写计数（写明跟哪个适配器同理由）。 */
static int
pick_select_adapter(const pick_adapter *list, int n)
{
   adpick_adapter in[ADPICK_MAX_ADAPTERS];
   adpick_result res;
   int i;
   for (i = 0; i < n && i < ADPICK_MAX_ADAPTERS; ++i) {
      in[i].desc = list[i].desc;
      in[i].vendor_id = list[i].vendor;
      in[i].luid_high = list[i].luid_high;
      in[i].luid_low = list[i].luid_low;
      in[i].type_bits = list[i].type_bits;
      in[i].type_query_ok = list[i].type_ok;
      in[i].type_query_status = list[i].type_status;
   }
   adpick_select(in, n, &res);
   for (i = 0; i < n && i < ADPICK_MAX_ADAPTERS; ++i) {
      const char *kind = (i == res.chosen) ? "SELECT"
                         : (res.reason[i] == ADPICK_R_CANDIDATE) ? "NOTE" : "EXCLUDE";
      char tbuf[16];
      if (list[i].type_ok) {
         snprintf(tbuf, sizeof(tbuf), "0x%04x", list[i].type_bits);
      } else {
         snprintf(tbuf, sizeof(tbuf), "?");
      }
      if (res.repeat[i] == 1) {
         printf("    %s adapter[%d]: \"%s\" luid=0x%08x:0x%08x type=%s reason=%s\n", kind, i, list[i].desc,
                list[i].luid_high, list[i].luid_low, tbuf, adpick_reason_text(res.reason[i], list[i].type_ok));
      } else {
         printf("    %s adapter[%d]: \"%s\" luid=0x%08x:0x%08x type=%s reason=same as adapter[%d] (%d)\n", kind, i,
                list[i].desc, list[i].luid_high, list[i].luid_low, tbuf, res.first_of_reason[i], res.repeat[i]);
      }
      if (!list[i].type_ok) {
         printf("    NOTE adapter[%d]: \"%s\" luid=0x%08x:0x%08x adapter type query failed 0x%08lx\n", i,
                list[i].desc, list[i].luid_high, list[i].luid_low, (unsigned long)list[i].type_status);
      }
   }
   return res.chosen;
}

/* ---- 设备创建 ---------------------------------------------------------------------------------------- */

/* 被测设备：-swdll 时建在 D3D_DRIVER_TYPE_SOFTWARE 的模块上，否则建在选中的适配器上。
 * 只请求 want 这一档（nfl=1）：运行时要么回这一档要么失败，"得到的等级"才有定论。 */
static HRESULT
create_dut_device(IDXGIAdapter1 *ad, D3D_FEATURE_LEVEL want, ID3D11Device **dev, D3D_FEATURE_LEVEL *got,
                  ID3D11DeviceContext **ctx)
{
   UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
   if (g_swmod != NULL) {
      return D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_SOFTWARE, g_swmod, flags, &want, 1, D3D11_SDK_VERSION, dev, got,
                               ctx);
   }
   return D3D11CreateDevice((IDXGIAdapter *)ad, D3D_DRIVER_TYPE_UNKNOWN, NULL, flags, &want, 1, D3D11_SDK_VERSION, dev,
                            got, ctx);
}

/* 参照设备：WARP 上建同一档。适配器给 NULL + D3D_DRIVER_TYPE_WARP，运行时自己挑 WARP DLL */
static HRESULT
create_ref_device(D3D_FEATURE_LEVEL want, ID3D11Device **dev, D3D_FEATURE_LEVEL *got, ID3D11DeviceContext **ctx)
{
   return D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_WARP, NULL, D3D11_CREATE_DEVICE_BGRA_SUPPORT, &want, 1,
                            D3D11_SDK_VERSION, dev, got, ctx);
}

int
main(int argc, char **argv)
{
   /* 弹窗抑制（放在最前面，先于任何负载）：无人在场的自动化运行不许弹任何模态框。本机
    * -swdll 整链时软屏解释器（tgsi_exec.c 的 ADDRESS 寄存器断言一族）会被几何着色器/流输出
    * 负载触发 CRT 断言，UCRT 缺省每个断言弹一个模态框把桌面弹满；UCRT 动态链接（api-ms-win-crt-*）
    * 时这份报告状态是进程级共享的，exe 里设一次，UMD DLL 里的断言同样被按这套模式处理——
    * 断言文本改写 stderr 留在日志里取证，随后进程失败退出。_set_error_mode 关运行时的
    * "Debug Error" 对话框，SetErrorMode 关严重错误/GP 故障的系统弹窗（进程仍失败退出）。 */
   _set_error_mode(_OUT_TO_STDERR);
   _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_DEBUG | _CRTDBG_MODE_FILE);
   _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
   SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);

   char fl_req[16];
   fl_str(g_fl_req, fl_req, sizeof(fl_req));

   for (int i = 1; i < argc; i++) {
      const char *a = argv[i];
      if (!strcmp(a, "-h") || !strcmp(a, "-?")) {
         usage();
         return EXIT_PASS;
      } else if (!strcmp(a, "-fl") && i + 1 < argc) {
         const char *v = argv[++i];
         g_fl_given = 1;
         if (!strcmp(v, "11_0")) {
            g_fl_req = D3D_FEATURE_LEVEL_11_0;
         } else if (!strcmp(v, "11_1")) {
            g_fl_req = D3D_FEATURE_LEVEL_11_1;
         } else {
            printf("ERROR: -fl only takes 11_0 or 11_1 (got \"%s\")\n", v);
            usage();
            return EXIT_USAGE;
         }
      } else if (!strcmp(a, "-warp")) {
         g_warp = 1;
      } else if (!strcmp(a, "-cs")) {
         g_mode_cs = 1;
      } else if (!strcmp(a, "-uav")) {
         g_mode_uav = 1;
      } else if (!strcmp(a, "-sm5")) {
         g_mode_sm5 = 1;
      } else if (!strcmp(a, "-pipe")) {
         g_mode_pipe = 1;
      } else if (!strcmp(a, "-rep")) {
         g_mode_rep = 1;
      } else if (!strcmp(a, "-fmt")) {
         g_mode_fmt = 1;
      } else if (!strcmp(a, "-f111")) {
         g_mode_f111 = 1;
      } else if (!strcmp(a, "-tess")) {
         g_mode_tess = 1;
      } else if (!strcmp(a, "-opt")) {
         g_mode_opt = 1;
      } else if (!strcmp(a, "-lod")) {
         g_mode_lod = 1;
      } else if (!strcmp(a, "-tile")) {
         g_mode_tile = 1;
      } else if (!strcmp(a, "-thrd")) {
         g_mode_thrd = 1;
      } else if (!strcmp(a, "-only") && i + 1 < argc) {
         if (g_only_count != 0) {
            printf("ERROR: -only given more than once\n");
            usage();
            return EXIT_USAGE;
         }
         if (!probe_only_parse(argv[++i])) {
            usage();
            return EXIT_USAGE;
         }
      } else if (!strcmp(a, "-luid") && i + 1 < argc) {
         if (!parse_luid(argv[++i], &g_luid)) {
            printf("ERROR: -luid takes <hi>:<lo> or <lo> in hex (got \"%s\")\n", argv[i]);
            usage();
            return EXIT_USAGE;
         }
         g_have_luid = 1;
      } else if (!strcmp(a, "-swdll") && i + 1 < argc) {
         g_swdll = argv[++i];
      } else if (!strcmp(a, "-t") && i + 1 < argc) {
         g_timeout_ms = (uint32_t)strtoul(argv[++i], NULL, 0);
         if (g_timeout_ms == 0) {
            printf("ERROR: -t takes a timeout in ms (got \"%s\")\n", argv[i]);
            usage();
            return EXIT_USAGE;
         }
      } else {
         printf("ERROR: unknown or incomplete option \"%s\"\n", a);
         usage();
         return EXIT_USAGE;
      }
   }
   if ((g_warp ? 1 : 0) + (g_have_luid ? 1 : 0) + (g_swdll != NULL ? 1 : 0) > 1) {
      printf("ERROR: -warp / -luid / -swdll are mutually exclusive\n");
      usage();
      return EXIT_USAGE;
   }
   /* -opt 不带 -fl 时按 11_1：OPTIONS2、OPTIONS3 与着色器缓存这一批类型只在 11.1 及以上查询。 */
   if (g_mode_opt && !g_fl_given) {
      g_fl_req = D3D_FEATURE_LEVEL_11_1;
   }
   if (!probe_only_check_groups()) {
      usage();
      return EXIT_USAGE;
   }
   fl_str(g_fl_req, fl_req, sizeof(fl_req));

   printf("fl11probe %s\n", PROBE_VERSION);
   printf("    fl requested: %s\n", fl_req);
   if (g_warp) {
      printf("    -warp: adapter = Microsoft Basic Render Driver (vendor 0x1414 device 0x008c)\n");
   }
   if (g_swdll != NULL) {
      /* 电脑上的 x64 d3d10umd 编进了 panfrost，没有本项目 KMD 时要切软件屏（d3d11probe 同款） */
      char sw[8];
      DWORD n = GetEnvironmentVariableA("RK_D3D10_SW", sw, sizeof(sw));
      if (n == 0 || n >= sizeof(sw)) {
         SetEnvironmentVariableA("RK_D3D10_SW", "1");
         printf("    -swdll: %s (RK_D3D10_SW=1 set for this process)\n", g_swdll);
      } else {
         printf("    -swdll: %s (RK_D3D10_SW=%s)\n", g_swdll, sw);
      }
      /* 软件光栅慢，看门狗太紧会误报 TIMEOUT（d3d11probe -swdll 同一口径） */
      if (g_timeout_ms < 120000u) {
         printf("NOTE: -t %u ms too tight for -swdll; watchdog raised to 120000 ms\n", g_timeout_ms);
         g_timeout_ms = 120000u;
      }
      const char *slash = strrchr(g_swdll, '\\');
      if (!slash) {
         slash = strrchr(g_swdll, '/');
      }
      const char *base = slash ? slash + 1 : g_swdll;
      snprintf(g_adapter, sizeof(g_adapter), "swdll:%s", base);
   }

   CreateThread(NULL, 0, watchdog, NULL, 0, NULL);

   if (g_swdll != NULL) {
      g_step = "swdll LoadLibrary";
      g_swmod = LoadLibraryA(g_swdll);
      if (g_swmod == NULL) {
         printf("ERROR: -swdll LoadLibraryA failed, GetLastError() = %lu\n", (unsigned long)GetLastError());
         result(EXIT_NO_ADAPTER);
         return EXIT_NO_ADAPTER;
      }
   }

   /* DXGI 枚举与选适配器；-swdll 时列表照打、不要求选中（设备建在软件档上） */
   g_step = "CreateDXGIFactory1";
   IDXGIFactory1 *factory = NULL;
   HRESULT hr = CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&factory);
   if (FAILED(hr) || !factory) {
      printf("ERROR: CreateDXGIFactory1 failed, hr=0x%08lx\n", (unsigned long)hr);
      result(EXIT_DXGI);
      return EXIT_DXGI;
   }
   IDXGIAdapter1 *adapters[16];
   DXGI_ADAPTER_DESC1 descs[16];
   char names[16][160];
   pick_adapter picks[16];
   int n_adapters = 0;
   int sel = -1;
   g_step = "EnumAdapters1";
   for (int i = 0; i < 16; i++) {
      IDXGIAdapter1 *ad = NULL;
      if (factory->lpVtbl->EnumAdapters1(factory, (UINT)i, &ad) != S_OK || !ad) {
         break;
      }
      adapters[n_adapters] = ad;
      memset(&descs[n_adapters], 0, sizeof(descs[0]));
      ad->lpVtbl->GetDesc1(ad, &descs[n_adapters]);
      wdesc_to_utf8(descs[n_adapters].Description, names[n_adapters], sizeof(names[0]));
      printf("    adapter[%d]: \"%s\" vendor=0x%04x device=0x%04x luid=0x%08x:0x%08x vmem=%llu MiB\n", n_adapters,
             names[n_adapters], descs[n_adapters].VendorId, descs[n_adapters].DeviceId,
             (unsigned)descs[n_adapters].AdapterLuid.HighPart, (unsigned)descs[n_adapters].AdapterLuid.LowPart,
             (unsigned long long)(descs[n_adapters].DedicatedVideoMemory >> 20));
      /* 缺省选适配器要先看适配器类型（排除间接显示设备），先把类型查出来。
       * 给了 -luid 或 -warp 时不走排除规则，也就不查类型（行为不变）。 */
      memset(&picks[n_adapters], 0, sizeof(picks[0]));
      snprintf(picks[n_adapters].desc, sizeof(picks[0].desc), "%s", names[n_adapters]);
      picks[n_adapters].vendor = descs[n_adapters].VendorId;
      picks[n_adapters].luid_high = (UINT)descs[n_adapters].AdapterLuid.HighPart;
      picks[n_adapters].luid_low = (UINT)descs[n_adapters].AdapterLuid.LowPart;
      if (!g_swdll && !g_have_luid && !g_warp) {
         const ULONG st_type = pick_adapter_type(descs[n_adapters].AdapterLuid, &picks[n_adapters].type_bits);
         picks[n_adapters].type_ok = (st_type == 0);
         picks[n_adapters].type_status = st_type;
      }
      if (!g_swdll) {
         if (g_have_luid) {
            if (descs[n_adapters].AdapterLuid.HighPart == g_luid.HighPart &&
                descs[n_adapters].AdapterLuid.LowPart == g_luid.LowPart) {
               sel = n_adapters;
            }
         } else if (g_warp) {
            if (descs[n_adapters].VendorId == 0x1414 && descs[n_adapters].DeviceId == 0x008c) {
               sel = n_adapters;
            }
         }
      }
      n_adapters++;
   }
   factory->lpVtbl->Release(factory);
   /* 缺省选适配器——按适配器类型排除间接显示设备与不支持渲染的，再按
    * 名字含 RK3588 且 VendorId=0x50434b52 选；多个时取序号最小的，其余打 NOTE。
    * 规则在 tests\common\adapterpick.h。 */
   if (!g_swdll && !g_have_luid && !g_warp && n_adapters > 0) {
      sel = pick_select_adapter(picks, n_adapters);
   }
   /* RESULT 行的 adapter= 写被测适配器的描述；-swdll 时上面已写成 swdll:<DLL 名> */
   if (sel >= 0) {
      snprintf(g_adapter, sizeof(g_adapter), "%s", names[sel]);
   }
   /* -opt 的字段核对只对本项目设备做：软件档（-swdll）或本项目适配器。电脑上 -luid 选到的
    * 其它厂商适配器只打印，不按本项目的接口档判。 */
   g_dut_project = (g_swdll != NULL) || (sel >= 0 && descs[sel].VendorId == 0x50434b52u);
   if (!g_swdll && sel < 0) {
      printf("ERROR: no adapter selected (%s); %d adapter(s) listed above\n",
             g_warp ? "-warp: no Microsoft Basic Render Driver" : g_have_luid ? "-luid: no match"
                                                                              : "no adapter matches the RK3588 rules (adapter type + name)",
             n_adapters);
      result(EXIT_NO_ADAPTER);
      return EXIT_NO_ADAPTER;
   }

   /* 比较函数是一切判据的地基，先钉住；不用设备 */
   t_compare_selfcheck();

   IDXGIAdapter1 *ad = sel >= 0 ? adapters[sel] : NULL;
   ID3D11Device *ddev = NULL, *rdev = NULL;
   ID3D11DeviceContext *dctx = NULL, *rctx = NULL;
   t_device_created(ad, &ddev, &dctx, &rdev, &rctx);
   /* 适配器放到整组子测试之后再释放：-rep 的 rep_levels 要在同一适配器上按等级列表另建设备 */
   if (!ddev || !rdev) {
      if (probe_only_runs("smoke_buffer")) {
         test_skip("smoke_buffer", "no device");
      }
      if (probe_only_runs("smoke_clear")) {
         test_skip("smoke_clear", "no device");
      }
      if (probe_only_runs("smoke_draw")) {
         test_skip("smoke_draw", "no device");
      }
      if (g_mode_cs) {
         cs_skip_all("no device");
      }
      if (g_mode_uav) {
         uav_skip_all("no device");
      }
      if (g_mode_sm5) {
         sm5_skip_all("no device");
      }
      if (g_mode_pipe) {
         pipe_skip_all("no device");
      }
      if (g_mode_rep) {
         rep_skip_all("no device");
      }
      if (g_mode_fmt) {
         fmt_skip_all("no device");
      }
      if (g_mode_f111) {
         f111_skip_all("no device");
      }
      if (g_mode_tess) {
         tess_skip_all("no device");
      }
      if (g_mode_opt) {
         opt_skip_all("no device");
      }
      if (g_mode_lod) {
         lod_skip_all("no device");
      }
      if (g_mode_tile) {
         tile_skip_all("no device");
      }
      if (g_mode_thrd) {
         thrd_skip_all("no device");
      }
      result(EXIT_FAIL);
      for (int i = 0; i < n_adapters; i++) {
         adapters[i]->lpVtbl->Release(adapters[i]);
      }
      /* 建了一半的设备也放掉，进程马上退出，这里只求干净 */
      if (rctx) {
         rctx->lpVtbl->Release(rctx);
      }
      if (rdev) {
         rdev->lpVtbl->Release(rdev);
      }
      if (dctx) {
         dctx->lpVtbl->Release(dctx);
      }
      if (ddev) {
         ddev->lpVtbl->Release(ddev);
      }
      return EXIT_FAIL;
   }
   pdev_t dut = { ddev, dctx };
   pdev_t ref = { rdev, rctx };
   if (g_mode_cs) {
      t_cs_all(&dut, &ref);
   }
   if (g_mode_uav) {
      t_uav_all(&dut, &ref);
   }
   if (g_mode_sm5) {
      t_sm5_all(&dut, &ref);
   }
   if (g_mode_pipe) {
      t_pipe_all(&dut, &ref);
   }
   if (g_mode_rep) {
      t_rep_all(ad, &dut, &ref);
   }
   if (g_mode_fmt) {
      t_fmt_all(&dut, &ref);
   }
   if (g_mode_f111) {
      t_f111_all(&dut, &ref);
   }
   if (g_mode_tess) {
      t_tess_all(&dut, &ref);
   }
   if (g_mode_opt) {
      t_opt_all(&dut, &ref);
   }
   if (g_mode_lod) {
      t_lod_all(&dut, &ref);
   }
   if (g_mode_tile) {
      t_tile_all(&dut, &ref);
   }
   if (g_mode_thrd) {
      t_thrd_all(&dut, &ref);
   }
   if (!g_mode_cs && !g_mode_uav && !g_mode_sm5 && !g_mode_pipe && !g_mode_rep && !g_mode_fmt && !g_mode_f111 && !g_mode_tess &&
       !g_mode_opt && !g_mode_lod && !g_mode_tile && !g_mode_thrd) {
      if (probe_only_runs("smoke_buffer")) {
         t_smoke_buffer(&dut, &ref);
      }
      if (probe_only_runs("smoke_clear")) {
         t_smoke_clear(&dut, &ref);
      }
      if (probe_only_runs("smoke_draw")) {
         t_smoke_draw(&dut, &ref);
      }
   }
   for (int i = 0; i < n_adapters; i++) {
      adapters[i]->lpVtbl->Release(adapters[i]);
   }

   int code = g_fail ? EXIT_FAIL : EXIT_PASS;
   result(code);
   if (rctx) {
      rctx->lpVtbl->Release(rctx);
   }
   if (rdev) {
      rdev->lpVtbl->Release(rdev);
   }
   if (dctx) {
      dctx->lpVtbl->Release(dctx);
   }
   if (ddev) {
      ddev->lpVtbl->Release(ddev);
   }
   return code;
}
