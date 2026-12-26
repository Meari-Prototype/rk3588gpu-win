/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_video.h —— D3D12 视频组的框架与公共函数（模块文档
 * docs\video\testing\d3d12probe-video\）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：VID-TEST-D12V
 *
 * 本文件是 d3d12probe.c 的一部分：在 d3d12probe_vpure.h 之后、各视频组的头之前被包含，
 * 用 d3d12probe_core.c 的适配器表（g_ad）、d12p_test、d12p_buffer_create 与 d12p_queue_create。
 * 不单独编译。全部离屏：不建窗口，不在屏幕上绘制。
 *
 * 内容：
 *   - 运行参数：-Luid（只测一个适配器）与五个 -expect-*；-debuglayer 的两个函数在
 *     d3d12probe_core.c（建设备前开调试层，每个子项结束时把设备信息队列的消息逐条打 D12P-DBG
 *     行并清空）；
 *   - 运行函数 d12v_run_group：目标是 DXGI 枚举到的全部非软件适配器（给了 -Luid 时只取
 *     那一个），每个适配器建一次设备（先 11_0，建不成再 1_0_CORE），QI ID3D12VideoDevice，
 *     查一次 FEATURE_AREA_SUPPORT，再依次运行组里的子测试；每项开始前查
 *     GetDeviceRemovedReason，设备已被移除、上一项的栅栏等待超时或上一次没有换成设备时
 *     写一行原因并换一台新设备，换不成时这一项 FAIL、下一项开始前再换；每项结束时设备
 *     须未被移除，否则该项 FAIL；
 *   - 栅栏等待超时（d12v_queue_wait_value）：两层都判 FAIL，并把设备记为须重建。超时后
 *     GPU 可能仍在用这一项的对象，子测试照常释放对象，运行函数在下一项前换设备；
 *   - 判定的两层（d12v_fail、d12v_reject、d12v_own、d12v_skip），每项只打一行 TEST；
 *   - -vpure 的运行函数；
 *   - 视频队列与命令列表的建拆、执行与栅栏等待（D12V_QUEUE）；
 *   - 视频纹理（NV12、P010 等平面格式与单平面格式）的建立、按平面上传与读回（D12V_TEX）。
 * 供各视频组共用、当前已有的组未必调用的公共函数写成 static inline：编译以 /W4 /WX 进行，
 * 未被调用的非内联静态函数会报警告，内联函数不报。
 *
 * 判定的两层：
 *   - 通用项：D3D12 接口的规则给出的结果，对任何显卡都成立，所有目标适配器上都判。
 *     建对象或某一步被拒时（d12v_reject）在本驱动的适配器上判 FAIL，在别家显卡上判 SKIP
 *     并写哪一步与 hr。
 *   - 本驱动的取值（d12v_own）：只在本驱动的适配器上判；别家显卡上把不符的字段与读数
 *     写进一行 INFO，通用项都通过时该项打 SKIP reason=driver_specific_value。
 */
#ifndef D3D12PROBE_VIDEO_H
#define D3D12PROBE_VIDEO_H

/* SDK 26100 的 um\d3d12video.h 没有下面两个接口，IID 照 mesa 自带的 DirectX-Headers
 * （mesa-26.0.8\subprojects\DirectX-Headers-1.0\include\directx\d3d12video.h 的
 * IID_ID3D12VideoDevice4、IID_ID3D12VideoEncodeCommandList4）本地固化，只用于 QI 打印。 */
static const GUID d12v_iid_video_device4 = { 0xe59ad09eu, 0xf1aeu, 0x42bbu,
                                             { 0x89u, 0x83u, 0x9fu, 0x6eu, 0x55u, 0x86u, 0xc4u, 0xebu } };
static const GUID d12v_iid_encode_list4 = { 0x69aeb5b7u, 0x55f2u, 0x4012u,
                                            { 0x8bu, 0x73u, 0x3au, 0x88u, 0xd6u, 0x5au, 0x20u, 0x4cu } };

#define D12V_WAIT_MS 5000u /* 一次执行的栅栏等待上限 */
#define D12V_HR_TIMEOUT HRESULT_FROM_WIN32(WAIT_TIMEOUT) /* 栅栏等待超时 */

/* -debuglayer 的打开与排空（d12p_debug_layer_enable、d12p_debug_drain）在 d3d12probe_core.c，
 * 与 -sm6 共用；本组在建设备之后、每个子项结束时与换设备之前各排空一次。 */

/* 非 NULL：本项有一次栅栏等待超时（值是超时的一步），设备须在下一项前重建。超时后 GPU 可能仍在
 * 执行，已释放的对象可能仍被引用，设备不再可信。由 d12v_queue_wait_value 置位，运行函数换设备时清除。 */
static const char *g_vrebuild;

/* 记下须重建（只记第一次超时的一步） */
static void
d12v_mark_rebuild(const char *step)
{
   if (g_vrebuild == NULL)
      g_vrebuild = step;
}

/* ---- 运行参数（main 解析后写入） -------------------------------------------- */

static int g_vexpect[D12V_EXP_N] = { D12V_EXPECT_NONE, D12V_EXPECT_NONE, D12V_EXPECT_NONE, D12V_EXPECT_NONE,
                                     D12V_EXPECT_NONE, D12V_EXPECT_NONE };
static const char *const g_vexpect_names[D12V_EXP_N] = { "-expect-h264", "-expect-hevc", "-expect-av1",
                                                         "-expect-h264e", "-expect-hevce", "-expect-h264ltr" };
static int g_vluid_given;   /* 给了 -Luid */
static uint32_t g_vluid_hi; /* -Luid 的高 32 位 */
static uint32_t g_vluid_lo; /* -Luid 的低 32 位 */

/* ---- 子测试的上下文与判定 --------------------------------------------------- */

#define D12V_VERDICT_PASS 0
#define D12V_VERDICT_SKIP 1
#define D12V_VERDICT_FAIL 2

typedef struct D12V_CTX {
   unsigned idx;              /* 适配器序号（与 D12P-ADAPTER 的 a<n> 相同） */
   const D12P_ADAPTER *ad;    /* 适配器表的一项 */
   int own;                   /* 是本驱动的适配器 */
   ID3D12Device *dev;         /* 当前设备 */
   ID3D12VideoDevice *vdev;   /* 当前设备的视频接口 */
   const char *fl;            /* 设备建在哪个功能等级（"11_0" 或 "1_0_core"） */
   HRESULT area_hr;           /* 运行函数查 FEATURE_AREA_SUPPORT 的返回值 */
   D3D12_FEATURE_DATA_VIDEO_FEATURE_AREA_SUPPORT area; /* 查询失败时全为 0 */
   const char *test;          /* 正在运行的子测试名 */
   int verdict;               /* D12V_VERDICT_* */
   char why[512];             /* FAIL 或 SKIP 的原因（第一条） */
   char mism[768];            /* 别家显卡上与本驱动取值不符的字段 */
} D12V_CTX;

/* 明细行：D12P-VID a<n> test=<名> <内容> */
#if defined(__clang__) || defined(__GNUC__)
__attribute__((format(__printf__, 2, 3)))
#endif
static void
d12v_line(const D12V_CTX *c, const char *fmt, ...)
{
   char buf[1536];
   va_list ap;

   va_start(ap, fmt);
   vsnprintf(buf, sizeof(buf), fmt, ap);
   va_end(ap);
   printf("D12P-VID a%u test=%s %s\n", c->idx, c->test, buf);
}

/* 记一条原因：已有更重的结论时不覆盖（FAIL 高于 SKIP） */
static void
d12v_verdict(D12V_CTX *c, int verdict, const char *fmt, va_list ap)
{
   if (verdict < c->verdict || (verdict == c->verdict && c->why[0] != '\0'))
      return;
   c->verdict = verdict;
   vsnprintf(c->why, sizeof(c->why), fmt, ap);
}

/* 通用项不符：两层都判 FAIL。原因写哪一步、hr 与读数。 */
#if defined(__clang__) || defined(__GNUC__)
__attribute__((format(__printf__, 2, 3)))
#endif
static void
d12v_fail(D12V_CTX *c, const char *fmt, ...)
{
   va_list ap;

   va_start(ap, fmt);
   d12v_verdict(c, D12V_VERDICT_FAIL, fmt, ap);
   va_end(ap);
}

/* 通用的前提不成立（例如这一类视频区域不支持）：打 SKIP 并写原因 */
#if defined(__clang__) || defined(__GNUC__)
__attribute__((format(__printf__, 2, 3)))
#endif
static void
d12v_skip(D12V_CTX *c, const char *fmt, ...)
{
   va_list ap;

   va_start(ap, fmt);
   d12v_verdict(c, D12V_VERDICT_SKIP, fmt, ap);
   va_end(ap);
}

/* 建对象或某一步被拒：本驱动的适配器上 FAIL，别家显卡上 SKIP，都写哪一步与 hr。
 * 栅栏等待超时不是"被拒"：两层都判 FAIL。 */
static void
d12v_reject(D12V_CTX *c, const char *step, HRESULT hr)
{
   if (hr == D12V_HR_TIMEOUT)
      d12v_fail(c, "step=%s hr=0x%08lx fence wait timed out after %u ms", step, (unsigned long)hr, D12V_WAIT_MS);
   else if (c->own)
      d12v_fail(c, "step=%s hr=0x%08lx", step, (unsigned long)hr);
   else
      d12v_skip(c, "reason=%s hr=0x%08lx", step, (unsigned long)hr);
}

/* 把 text 追加到 buf 末尾（非空时先写 sep）。每次追加都给截断标记留出位置：放不下时在末尾
 * 写 " ...(truncated)"，此后的追加都丢弃，读者据此知道后面还有内容没有写出。 */
static void
d12v_append(char *buf, size_t size, const char *sep, const char *text)
{
   static const char mark[] = " ...(truncated)";
   const size_t ml = sizeof(mark) - 1;
   const size_t used = strlen(buf);
   const size_t sl = used ? strlen(sep) : 0;

   if (used >= ml && strcmp(buf + used - ml, mark) == 0)
      return;
   if (used + sl + strlen(text) + ml < size)
      snprintf(buf + used, size - used, "%s%s", used ? sep : "", text);
   else if (used + ml < size)
      memcpy(buf + used, mark, sizeof(mark));
}

/* 本驱动的取值：ok 为 0 时，本驱动的适配器上判 FAIL（原因是 fmt 写出的字段与读数），
 * 别家显卡上把它追加进 mism（装不下时带截断标记），运行函数在项末打 INFO 与 SKIP。返回 ok。 */
#if defined(__clang__) || defined(__GNUC__)
__attribute__((format(__printf__, 3, 4)))
#endif
static int
d12v_own(D12V_CTX *c, int ok, const char *fmt, ...)
{
   char buf[256];
   va_list ap;

   if (ok)
      return 1;
   va_start(ap, fmt);
   vsnprintf(buf, sizeof(buf), fmt, ap);
   va_end(ap);
   if (c->own) {
      d12v_fail(c, "driver_value %s", buf);
   } else {
      d12v_append(c->mism, sizeof(c->mism), " ", buf);
   }
   return 0;
}

/* 一项的结尾：设备被移除时该项 FAIL；本项有栅栏等待超时时 FAIL（不论调用方怎样记下）；
 * 否则按记下的结论打一行 TEST。 */
static void
d12v_finish(D12V_CTX *c)
{
   const HRESULT removed = c->dev != NULL ? c->dev->lpVtbl->GetDeviceRemovedReason(c->dev) : S_OK;
   char why[640];

   if (g_vrebuild != NULL)
      d12v_fail(c, "step=%s hr=0x%08lx fence wait timed out after %u ms", g_vrebuild, (unsigned long)D12V_HR_TIMEOUT,
                D12V_WAIT_MS);
   if (removed != S_OK) {
      snprintf(why, sizeof(why), "a%u device removed during the subtest reason=0x%08lx", c->idx,
               (unsigned long)removed);
      d12p_test(c->test, 0, why);
      return;
   }
   if (c->verdict == D12V_VERDICT_FAIL) {
      snprintf(why, sizeof(why), "a%u %s", c->idx, c->why);
      d12p_test(c->test, 0, why);
   } else if (c->verdict == D12V_VERDICT_SKIP) {
      printf("TEST %-12s SKIP a%u %s\n", c->test, c->idx, c->why);
   } else if (c->mism[0] != '\0') {
      printf("D12P-VID a%u test=%s INFO driver_specific_value %s\n", c->idx, c->test, c->mism);
      printf("TEST %-12s SKIP a%u reason=driver_specific_value generic=pass fields=%s\n", c->test, c->idx, c->mism);
   } else {
      d12p_test(c->test, 1, "");
   }
}

/* -expect-* 的文字（明细行用） */
static const char *
d12v_expect_text(int e)
{
   return e == 1 ? "on" : e == 0 ? "off" : "none";
}

/* ---- 本驱动适配器的判别 ------------------------------------------------------ */

/* 查适配器类型位（D3DKMT_ADAPTERTYPE）。成功返回 0 并写 *bits，失败返回 NTSTATUS。 */
static ULONG
d12v_adapter_type_bits(LUID luid, uint32_t *bits)
{
   D3DKMT_OPENADAPTERFROMLUID oa;
   D3DKMT_ADAPTERTYPE at;
   D3DKMT_QUERYADAPTERINFO q;
   D3DKMT_CLOSEADAPTER ca;
   NTSTATUS st;

   memset(&oa, 0, sizeof(oa));
   oa.AdapterLuid = luid;
   st = D3DKMTOpenAdapterFromLuid(&oa);
   if (st != 0)
      return (ULONG)st;
   memset(&at, 0, sizeof(at));
   memset(&q, 0, sizeof(q));
   q.hAdapter = oa.hAdapter;
   q.Type = KMTQAITYPE_ADAPTERTYPE;
   q.pPrivateDriverData = &at;
   q.PrivateDriverDataSize = (UINT)sizeof(at);
   st = D3DKMTQueryAdapterInfo(&q);
   memset(&ca, 0, sizeof(ca));
   ca.hAdapter = oa.hAdapter;
   (void)D3DKMTCloseAdapter(&ca);
   if (st != 0)
      return (ULONG)st;
   *bits = (uint32_t)at.Value;
   return 0u;
}

/* ---- 设备 ---------------------------------------------------------------------- */

static void
d12v_device_release(D12V_CTX *c)
{
   if (c->vdev != NULL)
      c->vdev->lpVtbl->Release(c->vdev);
   if (c->dev != NULL)
      c->dev->lpVtbl->Release(c->dev);
   c->vdev = NULL;
   c->dev = NULL;
}

/* 建设备（先 11_0，建不成再 1_0_CORE）、QI ID3D12VideoDevice、查 FEATURE_AREA_SUPPORT。
 * 建成的设备先查 GetDeviceRemovedReason：不是 S_OK 时（运行时把同一适配器上尚未销毁的旧设备
 * 交回来时即如此）按建设备失败处理，*create_hr 写移除原因。
 * 写一行 D12P-VID a<n> test=<why> device ...。返回 1 = 设备与视频接口都取得；
 * 0 = 没有设备（*create_hr 是建设备的返回值或新设备的移除原因）或没有视频接口（*qi_hr）。 */
static int
d12v_device_open(PfnD3D12CreateDevice create12, D12V_CTX *c, const char *why, HRESULT *create_hr, HRESULT *qi_hr)
{
   HRESULT hr11, hrc = S_OK, qi = E_FAIL, removed = S_OK;

   c->fl = "11_0";
   hr11 = create12((IUnknown *)c->ad->dxgi, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&c->dev);
   if (FAILED(hr11) || c->dev == NULL) {
      c->dev = NULL;
      c->fl = "1_0_core";
      hrc = create12((IUnknown *)c->ad->dxgi, D3D_FEATURE_LEVEL_1_0_CORE, &IID_ID3D12Device, (void **)&c->dev);
      if (FAILED(hrc))
         c->dev = NULL;
   }
   if (c->dev != NULL) {
      removed = c->dev->lpVtbl->GetDeviceRemovedReason(c->dev);
      if (removed != S_OK) {
         c->dev->lpVtbl->Release(c->dev);
         c->dev = NULL;
      }
   }
   memset(&c->area, 0, sizeof(c->area));
   c->area_hr = E_FAIL;
   if (c->dev != NULL) {
      qi = c->dev->lpVtbl->QueryInterface(c->dev, &IID_ID3D12VideoDevice, (void **)&c->vdev);
      if (FAILED(qi))
         c->vdev = NULL;
   }
   if (c->vdev != NULL)
      c->area_hr = c->vdev->lpVtbl->CheckFeatureSupport(c->vdev, D3D12_FEATURE_VIDEO_FEATURE_AREA_SUPPORT, &c->area,
                                                        (UINT)sizeof(c->area));
   if (FAILED(c->area_hr))
      memset(&c->area, 0, sizeof(c->area));
   printf("D12P-VID a%u test=%s device fl=%s hr_11_0=0x%08lx hr_1_0_core=0x%08lx removed=0x%08lx "
          "qi_video_device=0x%08lx area_hr=0x%08lx decode=%d process=%d encode=%d\n",
          c->idx, why, c->dev != NULL ? c->fl : "none", (unsigned long)hr11, (unsigned long)hrc, (unsigned long)removed,
          (unsigned long)qi, (unsigned long)c->area_hr, c->area.VideoDecodeSupport ? 1 : 0,
          c->area.VideoProcessSupport ? 1 : 0, c->area.VideoEncodeSupport ? 1 : 0);
   *create_hr = c->dev != NULL ? S_OK : removed != S_OK ? removed : (FAILED(hrc) ? hrc : hr11);
   *qi_hr = qi;
   return c->dev != NULL && c->vdev != NULL;
}

/* ---- 运行函数 ---------------------------------------------------------------- */

/* 一个视频子测试：只用 ctx 里的设备与视频接口，结论经 d12v_fail/d12v_reject/d12v_own/
 * d12v_skip 记下，由运行函数打 TEST 行。 */
typedef struct D12V_SUBTEST {
   const char *name;
   void (*run)(D12V_CTX *c);
} D12V_SUBTEST;

/* 一组视频子测试。sw 是开关名（INFO group 行用）。 */
typedef struct D12V_GROUP {
   const char *sw;
   const D12V_SUBTEST *tests;
   unsigned n;
} D12V_GROUP;

/* 适配器是这组的目标：硬件适配器；给了 -Luid 时只有 LUID 相同的那一个 */
static int
d12v_is_target(const D12P_ADAPTER *a)
{
   if (a->software)
      return 0;
   if (g_vluid_given)
      return (uint32_t)a->luid.HighPart == g_vluid_hi && (uint32_t)a->luid.LowPart == g_vluid_lo;
   return 1;
}

/* 一个适配器整组没有运行：每项一行。本驱动的适配器上建不成设备或取不到视频接口记 FAIL
 * （通用的建对象被拒），其余情况打 SKIP。 */
static void
d12v_group_not_run(const D12V_CTX *c, const D12V_GROUP *g, const char *reason, HRESULT hr, int fail)
{
   char why[160];

   for (unsigned t = 0; t < g->n; t++) {
      if (!d12p_only_want(g->tests[t].name)) {
         d12p_test_skip(g->tests[t].name, c->idx, "not_selected");
         continue;
      }
      if (fail) {
         snprintf(why, sizeof(why), "a%u step=%s hr=0x%08lx", c->idx, reason, (unsigned long)hr);
         d12p_test(g->tests[t].name, 0, why);
      } else {
         printf("TEST %-12s SKIP a%u reason=%s hr=0x%08lx\n", g->tests[t].name, c->idx, reason, (unsigned long)hr);
      }
   }
}

/* 运行一组视频子测试。先写 INFO group 行；没有目标适配器时记一次探针错误。 */
static void
d12v_run_group(PfnD3D12CreateDevice create12, const D12V_GROUP *g)
{
   unsigned targets = 0;

   printf("INFO group %s\n", g->sw);
   for (unsigned i = 0; i < g_nad; i++) {
      D12V_CTX c;
      HRESULT create_hr = S_OK, qi_hr = S_OK;
      uint32_t bits = 0;
      ULONG type_st;
      const char *prev = "create";

      if (!d12v_is_target(&g_ad[i]))
         continue;
      targets++;
      memset(&c, 0, sizeof(c));
      c.idx = i + 1u;
      c.ad = &g_ad[i];
      type_st = d12v_adapter_type_bits(g_ad[i].luid, &bits);
      c.own = d12v_pure_own_adapter(g_ad[i].desc, g_ad[i].ven, type_st == 0u, bits);
      printf("D12P-VID a%u adapter desc=\"%s\" ven=0x%x type_status=0x%08lx type_bits=0x%x own=%d "
             "expect h264=%s hevc=%s av1=%s h264e=%s hevce=%s h264ltr=%s\n",
             c.idx, g_ad[i].desc, g_ad[i].ven, (unsigned long)type_st, (unsigned)bits, c.own,
             d12v_expect_text(g_vexpect[D12V_EXP_H264]), d12v_expect_text(g_vexpect[D12V_EXP_HEVC]),
             d12v_expect_text(g_vexpect[D12V_EXP_AV1]), d12v_expect_text(g_vexpect[D12V_EXP_H264E]),
             d12v_expect_text(g_vexpect[D12V_EXP_HEVCE]), d12v_expect_text(g_vexpect[D12V_EXP_H264LTR]));
      c.test = "create";
      g_vrebuild = NULL;
      if (!d12v_device_open(create12, &c, "create", &create_hr, &qi_hr)) {
         d12p_debug_drain(c.dev);
         if (c.dev == NULL)
            d12v_group_not_run(&c, g, "create_device", create_hr, c.own);
         else
            d12v_group_not_run(&c, g, "no_video_device", qi_hr, c.own);
         d12v_device_release(&c);
         continue;
      }
      d12p_debug_drain(c.dev);
      for (unsigned t = 0; t < g->n; t++) {
         const HRESULT removed = c.dev != NULL ? c.dev->lpVtbl->GetDeviceRemovedReason(c.dev) : S_OK;

         c.test = g->tests[t].name;
         if (!d12p_only_want(c.test)) {
            d12p_test_skip(c.test, c.idx, "not_selected");
            continue;
         }
         if (c.dev == NULL || removed != S_OK || g_vrebuild != NULL) {
            /* 换一台新设备，这一项照常运行：上一项让设备被移除、上一项有栅栏等待超时（GPU 可能仍在用
             * 已释放的对象），或上一次没有换成（照 d12p_run_group：每项开始前再试一次） */
            if (c.dev != NULL && removed != S_OK)
               printf("D12P-DEV a%u device removed by %s reason=0x%08lx\n", c.idx, prev, (unsigned long)removed);
            else if (c.dev != NULL)
               printf("D12P-DEV a%u device recreated after %s: fence wait timed out at step=%s\n", c.idx, prev,
                      g_vrebuild);
            d12p_debug_drain(c.dev);
            d12v_device_release(&c);
            g_vrebuild = NULL;
            if (!d12v_device_open(create12, &c, c.test, &create_hr, &qi_hr)) {
               char why[200];

               snprintf(why, sizeof(why), "a%u no usable device after %s: create hr=0x%08lx qi hr=0x%08lx", c.idx, prev,
                        (unsigned long)create_hr, (unsigned long)qi_hr);
               d12p_test(c.test, 0, why);
               d12p_debug_drain(c.dev);
               d12v_device_release(&c);
               continue;
            }
            d12p_debug_drain(c.dev);
         }
         c.verdict = D12V_VERDICT_PASS;
         c.why[0] = '\0';
         c.mism[0] = '\0';
         g->tests[t].run(&c);
         d12p_debug_drain(c.dev);
         d12v_finish(&c);
         prev = c.test;
      }
      d12p_debug_drain(c.dev);
      d12v_device_release(&c);
   }
   if (targets == 0) {
      if (g_vluid_given)
         fprintf(stderr, "d3d12probe: %s found no hardware adapter with luid=%x:%x\n", g->sw, (unsigned)g_vluid_hi,
                 (unsigned)g_vluid_lo);
      else
         fprintf(stderr, "d3d12probe: %s found no hardware adapter\n", g->sw);
      g_fail++;
   }
}

/* -vpure：不建设备，逐项运行 d3d12probe_vpure.h 的核对函数。每项一行读数，再一行 TEST。 */
static void
d12v_pure_run(void)
{
   char out[1024];

   printf("INFO group -vpure\n");
   for (size_t i = 0; i < sizeof(d12v_pure_items) / sizeof(d12v_pure_items[0]); i++) {
      int ok;

      out[0] = '\0';
      ok = d12v_pure_items[i].check(out, sizeof(out));
      printf("D12P-VPURE test=%s %s\n", d12v_pure_items[i].name, out);
      d12p_test(d12v_pure_items[i].name, ok, out);
   }
}

/* ---- 队列与命令列表 -------------------------------------------------------------
 * 一个 D12V_QUEUE 是一条队列、一个分配器、一张命令列表、一个栅栏与一个事件。命令列表经
 * ID3D12Device4::CreateCommandList1 建成关闭状态（照 mesa d3d12 驱动建编码列表的写法），
 * 每次录制前 d12v_queue_begin 复位分配器与列表。列表的接口按类型取：
 *   DIRECT、COPY      ID3D12GraphicsCommandList
 *   VIDEO_DECODE      ID3D12VideoDecodeCommandList
 *   VIDEO_PROCESS     ID3D12VideoProcessCommandList1（ProcessFrames1）
 *   VIDEO_ENCODE      ID3D12VideoEncodeCommandList2（mesa 用的版本）
 * 各步的返回值写进 step/hr（第一次失败的一步），调用方据此 d12v_reject。 */

typedef struct D12V_QUEUE {
   D3D12_COMMAND_LIST_TYPE type;
   ID3D12CommandQueue *queue;
   ID3D12CommandAllocator *alloc;
   ID3D12CommandList *list;          /* 基接口（ExecuteCommandLists 用） */
   ID3D12GraphicsCommandList *gfx;   /* DIRECT、COPY */
   ID3D12VideoDecodeCommandList *dec; /* VIDEO_DECODE */
   ID3D12VideoProcessCommandList1 *proc; /* VIDEO_PROCESS */
   ID3D12VideoEncodeCommandList2 *enc;   /* VIDEO_ENCODE */
   ID3D12Fence *fence;
   UINT64 value; /* 最近一次 Signal 的值 */
   HANDLE event;
   const char *step; /* 第一次失败的一步；全成功时为 NULL */
   HRESULT hr;       /* 那一步的返回值 */
} D12V_QUEUE;

static inline const char *
d12v_list_type_name(D3D12_COMMAND_LIST_TYPE t)
{
   switch (t) {
   case D3D12_COMMAND_LIST_TYPE_DIRECT:
      return "direct";
   case D3D12_COMMAND_LIST_TYPE_COMPUTE:
      return "compute";
   case D3D12_COMMAND_LIST_TYPE_COPY:
      return "copy";
   case D3D12_COMMAND_LIST_TYPE_VIDEO_DECODE:
      return "video_decode";
   case D3D12_COMMAND_LIST_TYPE_VIDEO_PROCESS:
      return "video_process";
   case D3D12_COMMAND_LIST_TYPE_VIDEO_ENCODE:
      return "video_encode";
   default:
      return "other";
   }
}

/* 记第一次失败的一步。返回 hr 是否成功。 */
static int
d12v_queue_step(D12V_QUEUE *q, const char *step, HRESULT hr)
{
   if (FAILED(hr) && q->step == NULL) {
      q->step = step;
      q->hr = hr;
   }
   return SUCCEEDED(hr);
}

static void
d12v_queue_close(D12V_QUEUE *q)
{
   if (q->list != NULL)
      q->list->lpVtbl->Release(q->list);
   if (q->gfx != NULL)
      q->gfx->lpVtbl->Release(q->gfx);
   if (q->dec != NULL)
      q->dec->lpVtbl->Release(q->dec);
   if (q->proc != NULL)
      q->proc->lpVtbl->Release(q->proc);
   if (q->enc != NULL)
      q->enc->lpVtbl->Release(q->enc);
   if (q->alloc != NULL)
      q->alloc->lpVtbl->Release(q->alloc);
   if (q->fence != NULL)
      q->fence->lpVtbl->Release(q->fence);
   if (q->queue != NULL)
      q->queue->lpVtbl->Release(q->queue);
   if (q->event != NULL)
      CloseHandle(q->event);
   q->list = NULL;
   q->gfx = NULL;
   q->dec = NULL;
   q->proc = NULL;
   q->enc = NULL;
   q->alloc = NULL;
   q->fence = NULL;
   q->queue = NULL;
   q->event = NULL;
}

/* 建队列、分配器、关闭状态的列表、栅栏与事件。返回 S_OK 或第一次失败的返回值（同时
 * 写进 q->step/q->hr）；失败时已建的对象由 d12v_queue_close 释放。 */
static HRESULT
d12v_queue_open(ID3D12Device *dev, D3D12_COMMAND_LIST_TYPE type, D12V_QUEUE *q)
{
   ID3D12Device4 *dev4 = NULL;
   const IID *iid;
   void **slot;

   memset(q, 0, sizeof(*q));
   q->type = type;
   switch (type) {
   case D3D12_COMMAND_LIST_TYPE_VIDEO_DECODE:
      iid = &IID_ID3D12VideoDecodeCommandList;
      slot = (void **)&q->dec;
      break;
   case D3D12_COMMAND_LIST_TYPE_VIDEO_PROCESS:
      iid = &IID_ID3D12VideoProcessCommandList1;
      slot = (void **)&q->proc;
      break;
   case D3D12_COMMAND_LIST_TYPE_VIDEO_ENCODE:
      iid = &IID_ID3D12VideoEncodeCommandList2;
      slot = (void **)&q->enc;
      break;
   default:
      iid = &IID_ID3D12GraphicsCommandList;
      slot = (void **)&q->gfx;
      break;
   }
   if (!d12v_queue_step(q, "create_queue", d12p_queue_create(dev, type, &q->queue)) ||
       !d12v_queue_step(q, "create_allocator",
                        dev->lpVtbl->CreateCommandAllocator(dev, type, &IID_ID3D12CommandAllocator, (void **)&q->alloc)) ||
       !d12v_queue_step(q, "qi_device4", dev->lpVtbl->QueryInterface(dev, &IID_ID3D12Device4, (void **)&dev4)) ||
       !d12v_queue_step(q, "create_command_list",
                        dev4->lpVtbl->CreateCommandList1(dev4, 0, type, D3D12_COMMAND_LIST_FLAG_NONE, iid, slot)) ||
       !d12v_queue_step(q, "qi_command_list",
                        ((IUnknown *)*slot)->lpVtbl->QueryInterface((IUnknown *)*slot, &IID_ID3D12CommandList,
                                                                    (void **)&q->list)) ||
       !d12v_queue_step(q, "create_fence",
                        dev->lpVtbl->CreateFence(dev, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&q->fence))) {
      if (dev4 != NULL)
         dev4->lpVtbl->Release(dev4);
      return q->hr;
   }
   dev4->lpVtbl->Release(dev4);
   q->event = CreateEventW(NULL, FALSE, FALSE, NULL);
   if (q->event == NULL) {
      d12v_queue_step(q, "create_event", HRESULT_FROM_WIN32(GetLastError()));
      return q->hr;
   }
   return S_OK;
}

/* 录制前：复位分配器与列表（上一次执行须已等完） */
static HRESULT
d12v_queue_begin(D12V_QUEUE *q)
{
   HRESULT hr = q->alloc->lpVtbl->Reset(q->alloc);

   if (!d12v_queue_step(q, "reset_allocator", hr))
      return hr;
   if (q->dec != NULL)
      hr = q->dec->lpVtbl->Reset(q->dec, q->alloc);
   else if (q->proc != NULL)
      hr = q->proc->lpVtbl->Reset(q->proc, q->alloc);
   else if (q->enc != NULL)
      hr = q->enc->lpVtbl->Reset(q->enc, q->alloc);
   else
      hr = q->gfx->lpVtbl->Reset(q->gfx, q->alloc, NULL);
   d12v_queue_step(q, "reset_list", hr);
   return hr;
}

/* 关闭列表（不执行） */
static HRESULT
d12v_queue_close_list(D12V_QUEUE *q)
{
   HRESULT hr;

   if (q->dec != NULL)
      hr = q->dec->lpVtbl->Close(q->dec);
   else if (q->proc != NULL)
      hr = q->proc->lpVtbl->Close(q->proc);
   else if (q->enc != NULL)
      hr = q->enc->lpVtbl->Close(q->enc);
   else
      hr = q->gfx->lpVtbl->Close(q->gfx);
   d12v_queue_step(q, "close_list", hr);
   return hr;
}

/* 在 CPU 上等队列的栅栏到 value（上限 D12V_WAIT_MS），step 是失败时记下的一步。超时返回
 * D12V_HR_TIMEOUT；超时或没能确认完成（SetEventOnCompletion 或等待本身失败）时先把设备记为
 * 须重建再返回：调用方随后释放的对象可能仍被 GPU 引用。 */
static HRESULT
d12v_queue_wait_value(D12V_QUEUE *q, UINT64 value, const char *step)
{
   HRESULT hr;
   DWORD w;

   if (q->fence->lpVtbl->GetCompletedValue(q->fence) >= value)
      return S_OK;
   hr = q->fence->lpVtbl->SetEventOnCompletion(q->fence, value, q->event);
   if (!d12v_queue_step(q, "set_event", hr)) {
      d12v_mark_rebuild(step);
      return hr;
   }
   w = WaitForSingleObject(q->event, D12V_WAIT_MS);
   hr = w == WAIT_OBJECT_0 ? S_OK : w == WAIT_TIMEOUT ? D12V_HR_TIMEOUT : HRESULT_FROM_WIN32(GetLastError());
   if (FAILED(hr)) {
      d12v_mark_rebuild(step);
      d12v_queue_step(q, step, hr);
   }
   return hr;
}

/* 在队列上 Signal 下一个值并在 CPU 上等它（d12v_queue_wait_value）。超时返回 D12V_HR_TIMEOUT。 */
static HRESULT
d12v_queue_signal_wait(D12V_QUEUE *q)
{
   HRESULT hr;

   q->value++;
   hr = q->queue->lpVtbl->Signal(q->queue, q->fence, q->value);
   if (!d12v_queue_step(q, "signal", hr))
      return hr;
   return d12v_queue_wait_value(q, q->value, "wait");
}

/* 关闭列表、执行、Signal 并等完 */
static HRESULT
d12v_queue_finish(D12V_QUEUE *q)
{
   HRESULT hr = d12v_queue_close_list(q);

   if (FAILED(hr))
      return hr;
   q->queue->lpVtbl->ExecuteCommandLists(q->queue, 1, &q->list);
   return d12v_queue_signal_wait(q);
}

/* ---- 视频纹理 -------------------------------------------------------------------
 * 默认堆上的二维纹理，一级 mip，初始状态 COMMON。平面格式（NV12、P010）每层两个平面，
 * 子资源号 = 层 + 平面 × 层数（D3D12CalcSubresource，MipLevels 为 1）。
 * 上传与读回用"紧凑排列"的 CPU 内存：各平面依次排列，每个平面 rows 行、每行 row_bytes
 * 字节（GetCopyableFootprints 的 NumRows 与 RowSizeInBytes），行间无填充。纹理在调用前后
 * 都处于 COMMON，拷贝时由 COMMON 隐式提升（D3D12 的隐式状态转换规则对任何纹理都允许这两种
 * 拷贝状态）：
 *   - 上传须经复制队列：纹理提升到 COPY_DEST，复制队列执行完毕后衰减回 COMMON。直接队列上
 *     提升到写状态 COPY_DEST 的纹理（不带 SIMULTANEOUS_ACCESS）执行完不衰减，之后视频队列按
 *     COMMON 转换就与实际状态不符；
 *   - 读回可经直接队列（提升到只读的 COPY_SOURCE，执行完衰减回 COMMON）或复制队列。 */

#define D12V_MAX_PLANES 2

typedef struct D12V_TEX {
   ID3D12Resource *res;
   D3D12_RESOURCE_DESC desc;
} D12V_TEX;

/* 一层的平面布局 */
typedef struct D12V_LAYOUT {
   unsigned planes;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp[D12V_MAX_PLANES]; /* 偏移按一块缓冲依次排 */
   UINT rows[D12V_MAX_PLANES];
   UINT64 row_bytes[D12V_MAX_PLANES];
   UINT64 buffer_bytes; /* 上传或回读缓冲的大小 */
   UINT64 packed_bytes; /* 紧凑排列的总字节数 */
} D12V_LAYOUT;

static unsigned
d12v_format_planes(DXGI_FORMAT f)
{
   return (f == DXGI_FORMAT_NV12 || f == DXGI_FORMAT_P010 || f == DXGI_FORMAT_P016) ? 2u : 1u;
}

static inline void
d12v_tex_release(D12V_TEX *t)
{
   if (t->res != NULL)
      t->res->lpVtbl->Release(t->res);
   t->res = NULL;
}

/* 建纹理（默认堆、COMMON）。layers 是数组层数；flags 是资源标志（例如解码参考专用）。 */
static inline HRESULT
d12v_tex_create(ID3D12Device *dev, DXGI_FORMAT fmt, UINT width, UINT height, UINT16 layers,
                D3D12_RESOURCE_FLAGS flags, D12V_TEX *t)
{
   D3D12_HEAP_PROPERTIES props;

   memset(t, 0, sizeof(*t));
   memset(&props, 0, sizeof(props));
   props.Type = D3D12_HEAP_TYPE_DEFAULT;
   props.CreationNodeMask = 1;
   props.VisibleNodeMask = 1;
   t->desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
   t->desc.Width = width;
   t->desc.Height = height;
   t->desc.DepthOrArraySize = layers;
   t->desc.MipLevels = 1;
   t->desc.Format = fmt;
   t->desc.SampleDesc.Count = 1;
   t->desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
   t->desc.Flags = flags;
   return dev->lpVtbl->CreateCommittedResource(dev, &props, D3D12_HEAP_FLAG_NONE, &t->desc, D3D12_RESOURCE_STATE_COMMON,
                                               NULL, &IID_ID3D12Resource, (void **)&t->res);
}

/* 第 layer 层第 plane 个平面的子资源号 */
static UINT
d12v_tex_subresource(const D12V_TEX *t, UINT layer, UINT plane)
{
   return layer + plane * (UINT)t->desc.DepthOrArraySize;
}

/* 一层各平面的拷贝布局，偏移在一块缓冲里依次排（每段按 512 字节对齐） */
static void
d12v_tex_layout(ID3D12Device *dev, const D12V_TEX *t, UINT layer, D12V_LAYOUT *lay)
{
   UINT64 off = 0;

   memset(lay, 0, sizeof(*lay));
   lay->planes = d12v_format_planes(t->desc.Format);
   for (unsigned p = 0; p < lay->planes; p++) {
      UINT64 total = 0;

      dev->lpVtbl->GetCopyableFootprints(dev, &t->desc, d12v_tex_subresource(t, layer, p), 1, off, &lay->fp[p],
                                         &lay->rows[p], &lay->row_bytes[p], &total);
      off = (off + total + D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT - 1) &
            ~(UINT64)(D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT - 1);
      lay->packed_bytes += (UINT64)lay->rows[p] * lay->row_bytes[p];
   }
   lay->buffer_bytes = off;
}

/* 录一次纹理与缓冲之间的拷贝：to_tex 为 1 时缓冲 → 纹理，否则纹理 → 缓冲 */
static void
d12v_tex_copy_cmds(D12V_QUEUE *cq, const D12V_TEX *t, UINT layer, const D12V_LAYOUT *lay, ID3D12Resource *buf,
                   int to_tex)
{
   for (unsigned p = 0; p < lay->planes; p++) {
      D3D12_TEXTURE_COPY_LOCATION tl, bl;

      memset(&tl, 0, sizeof(tl));
      memset(&bl, 0, sizeof(bl));
      tl.pResource = t->res;
      tl.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
      tl.SubresourceIndex = d12v_tex_subresource(t, layer, p);
      bl.pResource = buf;
      bl.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
      bl.PlacedFootprint = lay->fp[p];
      if (to_tex)
         cq->gfx->lpVtbl->CopyTextureRegion(cq->gfx, &tl, 0, 0, 0, &bl, NULL);
      else
         cq->gfx->lpVtbl->CopyTextureRegion(cq->gfx, &bl, 0, 0, 0, &tl, NULL);
   }
}

/* 把紧凑排列的 data（lay.packed_bytes 字节）上传进第 layer 层。cq 须是 COPY 的 D12V_QUEUE
 * （见本节开头）；给了别的队列是探针自身的错误：写一行到 stderr、记一次探针错误并返回
 * E_UNEXPECTED。失败时返回值与一步写进 cq->step/cq->hr（上传缓冲的失败记为 "upload_buffer"）。 */
static inline HRESULT
d12v_tex_upload(ID3D12Device *dev, D12V_QUEUE *cq, const D12V_TEX *t, UINT layer, const void *data)
{
   D12V_LAYOUT lay;
   ID3D12Resource *up = NULL;
   unsigned char *map = NULL;
   const unsigned char *src = (const unsigned char *)data;
   HRESULT hr;

   if (cq->type != D3D12_COMMAND_LIST_TYPE_COPY) {
      fprintf(stderr, "d3d12probe: d12v_tex_upload was given a %s queue; uploads need a copy queue\n",
              d12v_list_type_name(cq->type));
      g_fail++;
      d12v_queue_step(cq, "probe_error_upload_queue_type", E_UNEXPECTED);
      return E_UNEXPECTED;
   }
   d12v_tex_layout(dev, t, layer, &lay);
   hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, lay.buffer_bytes, D3D12_RESOURCE_FLAG_NONE, &up);
   if (!d12v_queue_step(cq, "upload_buffer", hr))
      return hr;
   hr = up->lpVtbl->Map(up, 0, NULL, (void **)&map);
   if (!d12v_queue_step(cq, "upload_map", hr)) {
      up->lpVtbl->Release(up);
      return hr;
   }
   for (unsigned p = 0; p < lay.planes; p++)
      for (UINT r = 0; r < lay.rows[p]; r++) {
         memcpy(map + lay.fp[p].Offset + (UINT64)r * lay.fp[p].Footprint.RowPitch, src, (size_t)lay.row_bytes[p]);
         src += lay.row_bytes[p];
      }
   up->lpVtbl->Unmap(up, 0, NULL);
   hr = d12v_queue_begin(cq);
   if (SUCCEEDED(hr)) {
      d12v_tex_copy_cmds(cq, t, layer, &lay, up, 1);
      hr = d12v_queue_finish(cq);
   }
   up->lpVtbl->Release(up);
   return hr;
}

/* 把第 layer 层读回成紧凑排列，写进 out（至少 lay.packed_bytes 字节，可先调
 * d12v_tex_layout 取大小）。失败的一步写进 cq->step/cq->hr。 */
static inline HRESULT
d12v_tex_readback(ID3D12Device *dev, D12V_QUEUE *cq, const D12V_TEX *t, UINT layer, void *out)
{
   D12V_LAYOUT lay;
   ID3D12Resource *rb = NULL;
   unsigned char *map = NULL;
   unsigned char *dst = (unsigned char *)out;
   D3D12_RANGE range;
   HRESULT hr;

   d12v_tex_layout(dev, t, layer, &lay);
   hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, lay.buffer_bytes, D3D12_RESOURCE_FLAG_NONE, &rb);
   if (!d12v_queue_step(cq, "readback_buffer", hr))
      return hr;
   hr = d12v_queue_begin(cq);
   if (SUCCEEDED(hr)) {
      d12v_tex_copy_cmds(cq, t, layer, &lay, rb, 0);
      hr = d12v_queue_finish(cq);
   }
   if (SUCCEEDED(hr)) {
      range.Begin = 0;
      range.End = (SIZE_T)lay.buffer_bytes;
      hr = rb->lpVtbl->Map(rb, 0, &range, (void **)&map);
      if (d12v_queue_step(cq, "readback_map", hr)) {
         for (unsigned p = 0; p < lay.planes; p++)
            for (UINT r = 0; r < lay.rows[p]; r++) {
               memcpy(dst, map + lay.fp[p].Offset + (UINT64)r * lay.fp[p].Footprint.RowPitch, (size_t)lay.row_bytes[p]);
               dst += lay.row_bytes[p];
            }
         range.End = 0;
         rb->lpVtbl->Unmap(rb, 0, &range);
      }
   }
   rb->lpVtbl->Release(rb);
   return hr;
}

/* ---- 本适配器的视频单元：节点元数据与 Escape 0xE08 -----------------------------
 * 本驱动报不报某个解码 profile 由该格式所在视频单元有没有节点决定（公共层 VideoCaps.h 的
 * CodecNodeAvailable）：VDPU121 与 RKJPEGD 的格式只看本单元有没有节点；VP9（VDPU381）还要
 * VIDEO_STATE 的 VideoEnable 与 Running 都为 1。探针按同一规则算期望：节点名取
 * KMTQAITYPE_NODEMETADATA 的 FriendlyName（驱动头 rk3588gpu_wddm.h 的 RKG_VID_NODE_NAME_STR_*），
 * VIDEO_STATE 取 Escape 0xE08（公开级、只读，不带 hDevice 即可发送）。读不到节点元数据时
 * 不判（期望为"没给"）。 */
#include "../../../driver/rk3588gpu_wddm.h" /* Escape 0xE08 的信封、rkgpu_video_state 与节点名 */

/* 读一次 Escape 0xE08 VIDEO_STATE。回 1 = 读到；0 = 读不到（why 写 NTSTATUS 与信封状态）。 */
static int
d12v_kmt_video_state(D3DKMT_HANDLE adapter, rkgpu_video_state *out, char *why, size_t cap)
{
   uint8_t buf[RKGPU_ESC_ARGS_OFFSET + sizeof(rkgpu_video_state)];
   rkgpu_esc_hdr *h = (rkgpu_esc_hdr *)buf;
   D3DKMT_ESCAPE e;
   NTSTATUS nt;

   memset(buf, 0, sizeof(buf));
   h->magic = RKGPU_ESC_MAGIC;
   h->abi = RKGPU_WDDM_ABI_VERSION;
   h->total_size = (uint32_t)sizeof(buf);
   h->args_size = 0u;
   h->status = 0;
   h->code = RKGPU_ESC_VIDEO_STATE;
   h->user_tag = 0x56444350ull ^ (uint64_t)RKGPU_ESC_VIDEO_STATE;
   memset(&e, 0, sizeof(e));
   e.hAdapter = adapter;
   e.Type = D3DKMT_ESCAPE_DRIVERPRIVATE;
   e.pPrivateDriverData = buf;
   e.PrivateDriverDataSize = (UINT)sizeof(buf);
   nt = D3DKMTEscape(&e);
   if (nt != 0 || h->status != 0 || h->args_size < RKGPU_VIDEO_STATE_SIZE_V5 ||
       h->args_size > (uint32_t)sizeof(*out)) {
      snprintf(why, cap, "Escape 0xE08 nt=0x%08lx status=0x%08lx bytes=%u (a version 5 or later answer of at most %u "
                         "byte(s) is needed)",
               (unsigned long)nt, (unsigned long)h->status, (unsigned)h->args_size, (unsigned)sizeof(*out));
      return 0;
   }
   memset(out, 0, sizeof(*out));
   memcpy(out, buf + RKGPU_ESC_ARGS_OFFSET, h->args_size);
   return 1;
}

/* 一个节点的元数据。NodeOrdinalAndAdapterIndex 的低 16 位是节点序（适配器序 0）。
 * 回 1 = 查到了；name 可为 NULL。 */
static int
d12v_kmt_node(D3DKMT_HANDLE adapter, UINT node, char *name, size_t cap)
{
   D3DKMT_NODEMETADATA nd;
   D3DKMT_QUERYADAPTERINFO q;

   if (name != NULL && cap != 0u)
      name[0] = '\0';
   memset(&nd, 0, sizeof(nd));
   nd.NodeOrdinalAndAdapterIndex = node;
   memset(&q, 0, sizeof(q));
   q.hAdapter = adapter;
   q.Type = KMTQAITYPE_NODEMETADATA;
   q.pPrivateDriverData = &nd;
   q.PrivateDriverDataSize = (UINT)sizeof(nd);
   if (D3DKMTQueryAdapterInfo(&q) != 0)
      return 0;
   if (name != NULL && cap > 1u)
      (void)WideCharToMultiByte(CP_UTF8, 0, nd.NodeData.FriendlyName, -1, name, (int)cap - 1, NULL, NULL);
   return 1;
}

/* 一个适配器的视频单元读数。节点号为 0 表示没有这个单元的节点。 */
typedef struct D12V_UNITS {
   int readable;      /* 节点元数据可读（节点 0 查得到） */
   UINT vdpu381;      /* VDPU381 的节点号 */
   UINT vdpu121;      /* VDPU121 的节点号 */
   UINT rkjpegd;      /* RKJPEGD 的节点号 */
   int state_ok;      /* VIDEO_STATE 读到 */
   rkgpu_video_state state;
} D12V_UNITS;

/* 用一个已打开的本适配器 KMT 句柄读节点表与 VIDEO_STATE（-vdeclegacy、-vdecjpeg 与本文件共用）。 */
static void
d12v_kmt_units(D3DKMT_HANDLE adapter, D12V_UNITS *u)
{
   char name[64], why[160];

   memset(u, 0, sizeof(*u));
   if (!d12v_kmt_node(adapter, 0u, NULL, 0u))
      return;
   u->readable = 1;
   for (UINT n = 1u; n < 32u; n++) {
      if (!d12v_kmt_node(adapter, n, name, sizeof(name)))
         break;
      if (strcmp(name, RKG_VID_NODE_NAME_STR_VDPU381) == 0)
         u->vdpu381 = n;
      else if (strcmp(name, RKG_VID_NODE_NAME_STR_VDPU121) == 0)
         u->vdpu121 = n;
      else if (strcmp(name, RKG_VID_NODE_NAME_STR_RKJPEGD) == 0)
         u->rkjpegd = n;
   }
   u->state_ok = d12v_kmt_video_state(adapter, &u->state, why, sizeof(why));
}

/* 当前适配器的视频单元读数：每个适配器第一次取用时开一个 KMT 句柄读一次，读完即关。
 * 不是本驱动的适配器或打不开时 readable 为 0。 */
static const D12V_UNITS *
d12v_units(const D12V_CTX *c)
{
   static D12V_UNITS units;
   static unsigned units_idx = 0xFFFFFFFFu;
   D3DKMT_OPENADAPTERFROMLUID oa;
   D3DKMT_CLOSEADAPTER ca;

   if (units_idx == c->idx)
      return &units;
   units_idx = c->idx;
   memset(&units, 0, sizeof(units));
   if (!c->own)
      return &units;
   memset(&oa, 0, sizeof(oa));
   oa.AdapterLuid = c->ad->luid;
   if (D3DKMTOpenAdapterFromLuid(&oa) != 0)
      return &units;
   d12v_kmt_units(oa.hAdapter, &units);
   memset(&ca, 0, sizeof(ca));
   ca.hAdapter = oa.hAdapter;
   (void)D3DKMTCloseAdapter(&ca);
   return &units;
}

/* 解码计划一行的期望（D12V_EXP_* 下标、D12V_EXP_UNIT_* 或 D12V_EXP_NEVER）在当前适配器上的取值：
 * 1（应报）、0（不应报）或 D12V_EXPECT_NONE（不判）。 */
static int
d12v_plan_expect(const D12V_CTX *c, int expect)
{
   const D12V_UNITS *u;

   if (expect >= 0)
      return g_vexpect[expect];
   if (expect == D12V_EXP_NEVER)
      return c->own ? 0 : D12V_EXPECT_NONE;
   u = d12v_units(c);
   if (!u->readable)
      return D12V_EXPECT_NONE;
   /* 驱动对每个格式都先要求 0xE08 读数被认（公共层 VideoCaps.h 的
    * CodecNodeAvailable 先判 VideoStateAbiOk），读不到或不认时三种单元都不判。 */
   if (!u->state_ok)
      return D12V_EXPECT_NONE;
   switch (expect) {
   case D12V_EXP_UNIT_VDPU381:
      return (u->vdpu381 != 0u && u->state.VideoEnable == 1u && u->state.Running == 1u) ? 1 : 0;
   case D12V_EXP_UNIT_VDPU121:
      return u->vdpu121 != 0u ? 1 : 0;
   case D12V_EXP_UNIT_RKJPEGD:
      return u->rkjpegd != 0u ? 1 : 0;
   default:
      return D12V_EXPECT_NONE;
   }
}

/* 期望的文字：由开关指定的写 on/off/none，按单元推导的写 "<单元>:on/off/none"，始终不报告的写 "never:off/none"。 */
static const char *
d12v_plan_expect_text(int expect, int value)
{
   static const char *const unit_names[3] = { "VDPU381", "VDPU121", "RKJPEGD" };
   static char buf[3][24];
   static unsigned slot;
   char *b;

   if (expect >= 0)
      return d12v_expect_text(value);
   b = buf[slot++ % 3u];
   if (expect == D12V_EXP_NEVER) {
      snprintf(b, sizeof(buf[0]), "never:%s", d12v_expect_text(value));
      return b;
   }
   snprintf(b, sizeof(buf[0]), "%s:%s",
            (expect <= D12V_EXP_UNIT_VDPU381 && expect >= D12V_EXP_UNIT_RKJPEGD)
               ? unit_names[D12V_EXP_UNIT_VDPU381 - expect]
               : "unit",
            d12v_expect_text(value));
   return b;
}

#endif /* D3D12PROBE_VIDEO_H */
