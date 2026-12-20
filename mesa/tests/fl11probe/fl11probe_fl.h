/* gpu-win/mesa/tests/fl11probe/fl11probe_fl.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * fl11probe 的 -rep 与 -fmt 子测试（文档号 D11-VAL-PFL）。
 * 文档：D11-VAL-PFL
 * -rep 的两项只读设备信息，不建资源、不画图：
 *   rep_levels  按单档与等级列表建设备，打返回码与运行时给的等级；判据是列表建出的等级等于
 *               该列表成员里单档建出的最高一档。
 *   rep_options 把应用经 CheckFeatureSupport 读到的能力结构原样打印；11_1 设备上要求
 *               11.1 必需的八项为真。
 * -fmt 的项建纹理、经计算着色器读回或画进渲染目标，与参照设备逐位比对：
 *   fmt_bptc    BC6H 与 BC7 四个格式的块解码；
 *   fmt_16bpp   三个 16 位格式的逐纹素解码；
 *   fmt_16bpp_rt565、fmt_16bpp_rt5551、fmt_16bpp_rt4444  各自的清屏、混合与 4 倍多重采样解析。
 * 本文件由 fl11probe.c 在框架的公共函数之后包含，直接使用框架的判据行、设备创建、编译、
 * 建资源、读回与比对函数。
 */
#ifndef FL11PROBE_FL_H
#define FL11PROBE_FL_H

/* 各次建设备的结果。got 只在建成时有效，hr 是 D3D11CreateDevice 的返回值。 */
typedef struct {
   HRESULT hr;
   D3D_FEATURE_LEVEL got;
   int ok;
} rep_dev_res;

/* 等级列表写成 "{11_1, 11_0}"，供输出与失败细节使用。 */
static void
rep_fl_list_str(const D3D_FEATURE_LEVEL *levels, UINT n, char *out, size_t outsz)
{
   size_t used = 0;
   if (outsz == 0) {
      return;
   }
   out[0] = '\0';
   used += (size_t)snprintf(out + used, outsz - used, "{");
   for (UINT i = 0; i < n && used < outsz; i++) {
      char one[16];
      fl_str(levels[i], one, sizeof(one));
      used += (size_t)snprintf(out + used, outsz - used, "%s%s", i ? ", " : "", one);
   }
   if (used < outsz) {
      snprintf(out + used, outsz - used, "}");
   }
}

/* 按给定的等级数组建一台设备，打一行返回码与得到的等级，随后立即释放。
 * 沿用框架的设备建法：-swdll 时建在软件驱动模块上，否则建在选中的适配器上；参照侧建在 WARP 上。
 * 这里自行调用 D3D11CreateDevice，是因为上报的判据要按等级列表建设备，而框架的
 * create_dut_device / create_ref_device 只收一档。 */
static void
rep_build_dev(const char *side, IDXGIAdapter1 *ad, int ref_side, const D3D_FEATURE_LEVEL *levels, UINT n,
              const char *label, rep_dev_res *r)
{
   const UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
   ID3D11Device *dev = NULL;
   ID3D11DeviceContext *ctx = NULL;
   char got[16];

   memset(r, 0, sizeof(*r));
   if (ref_side) {
      r->hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_WARP, NULL, flags, levels, n, D3D11_SDK_VERSION, &dev, &r->got,
                                &ctx);
   } else if (g_swmod != NULL) {
      r->hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_SOFTWARE, g_swmod, flags, levels, n, D3D11_SDK_VERSION, &dev,
                                &r->got, &ctx);
   } else {
      r->hr = D3D11CreateDevice((IDXGIAdapter *)ad, D3D_DRIVER_TYPE_UNKNOWN, NULL, flags, levels, n, D3D11_SDK_VERSION,
                                &dev, &r->got, &ctx);
   }
   r->ok = SUCCEEDED(r->hr) && dev != NULL;
   if (!r->ok) {
      r->got = (D3D_FEATURE_LEVEL)0;
   }
   fl_str(r->got, got, sizeof(got));
   printf("    rep_levels %s %-30s hr=0x%08lx fl=%s\n", side, label, (unsigned long)r->hr, got);
   fflush(stdout);
   if (ctx) {
      ctx->lpVtbl->Release(ctx);
   }
   if (dev) {
      dev->lpVtbl->Release(dev);
   }
}

/* 单档建设备用到的四档，下标与 rep_levels_side 的 singles 数组一致。 */
static int
rep_single_index(D3D_FEATURE_LEVEL lv)
{
   switch (lv) {
   case D3D_FEATURE_LEVEL_11_1: return 0;
   case D3D_FEATURE_LEVEL_11_0: return 1;
   case D3D_FEATURE_LEVEL_10_1: return 2;
   case D3D_FEATURE_LEVEL_10_0: return 3;
   default: return -1;
   }
}

/* 在一边上运行 rep_levels：先按四档各建一次单档设备，再按四个列表各建一次。
 * 判据（列表建出的等级等于成员里单档建出的最高一档）只用于被测侧；参照侧违反时另打一行
 * NOTE，不计入判据。bad 置 1 时 why 写第一处不符的细节。 */
static void
rep_levels_side(const char *side, IDXGIAdapter1 *ad, int ref_side, int *bad, char *why, size_t whysz)
{
   static const D3D_FEATURE_LEVEL singles[4] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0,
                                                 D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };
   static const D3D_FEATURE_LEVEL lists[4][4] = {
      { D3D_FEATURE_LEVEL_11_1 },
      { D3D_FEATURE_LEVEL_11_0 },
      { D3D_FEATURE_LEVEL_10_1 },
      { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 },
   };
   static const UINT list_n[4] = { 1, 1, 1, 4 };
   rep_dev_res sr[4];
   rep_dev_res lr;
   char label[48];

   for (int i = 0; i < 4; i++) {
      char one[16];
      fl_str(singles[i], one, sizeof(one));
      snprintf(label, sizeof(label), "single %s", one);
      rep_build_dev(side, ad, ref_side, &singles[i], 1, label, &sr[i]);
   }

   for (int i = 0; i < 4; i++) {
      char list_short[64], det[220], got[16], want[16];
      D3D_FEATURE_LEVEL max = (D3D_FEATURE_LEVEL)0;
      int any_single = 0;
      int bad_list = 0;

      rep_fl_list_str(lists[i], list_n[i], list_short, sizeof(list_short));
      snprintf(label, sizeof(label), "%s", list_short);
      rep_build_dev(side, ad, ref_side, lists[i], list_n[i], label, &lr);

      for (UINT k = 0; k < list_n[i]; k++) {
         const int idx = rep_single_index(lists[i][k]);
         if (idx >= 0 && sr[idx].ok) {
            any_single = 1;
            if (sr[idx].got > max) {
               max = sr[idx].got;
            }
         }
      }
      fl_str(lr.got, got, sizeof(got));
      fl_str(max, want, sizeof(want));
      if (!any_single) {
         /* 成员的单档建法全部失败时，列表也只能失败 */
         if (lr.ok) {
            bad_list = 1;
            snprintf(det, sizeof(det), "%s %s: list built fl=%s but no single level built", side, list_short, got);
         }
      } else if (!lr.ok || lr.got != max) {
         bad_list = 1;
         snprintf(det, sizeof(det), "%s %s: list %s (hr=0x%08lx fl=%s), highest single fl=%s", side, list_short,
                  lr.ok ? "built" : "failed", (unsigned long)lr.hr, got, want);
      }
      if (bad_list) {
         printf("    NOTE: rep_levels %s\n", det);
         fflush(stdout);
         if (!ref_side && !*bad) {
            *bad = 1;
            snprintf(why, whysz, "%s", det);
         }
      }
   }
}

/* rep_levels：两边各建一遍，判被测侧。 */
static void
t_rep_levels(IDXGIAdapter1 *ad)
{
   char why[300] = "";
   int bad = 0;
   g_step = "rep_levels device creation";
   rep_levels_side("dut", ad, 0, &bad, why, sizeof(why));
   rep_levels_side("ref", ad, 1, NULL, NULL, 0);
   if (bad) {
      test_fail("rep_levels", why);
   } else {
      test_pass("rep_levels", "list builds match the highest single-level build");
   }
}

/* 打印一边的六类能力结构。返回 D3D11_OPTIONS 的应答，供 11_1 的必需项核对；out 非空时
 * 复制该结构。查询失败的项打 unknown 与原样返回码，不当作判据。 */
static HRESULT
rep_options_side(const char *side, ID3D11Device *dev, D3D11_FEATURE_DATA_D3D11_OPTIONS *out)
{
   D3D11_FEATURE_DATA_D3D11_OPTIONS op;
   D3D11_FEATURE_DATA_THREADING th;
   D3D11_FEATURE_DATA_DOUBLES db;
   D3D11_FEATURE_DATA_D3D10_X_HARDWARE_OPTIONS x10;
   D3D11_FEATURE_DATA_ARCHITECTURE_INFO ai;
   D3D11_FEATURE_DATA_SHADER_MIN_PRECISION_SUPPORT mp;
   D3D11_FEATURE_DATA_D3D11_OPTIONS1 op1;
   char lv[16];
   HRESULT hr_op, hr;

   memset(&op, 0, sizeof(op));
   memset(&th, 0, sizeof(th));
   memset(&db, 0, sizeof(db));
   memset(&x10, 0, sizeof(x10));
   memset(&ai, 0, sizeof(ai));
   memset(&mp, 0, sizeof(mp));
   memset(&op1, 0, sizeof(op1));

   fl_str(dev->lpVtbl->GetFeatureLevel(dev), lv, sizeof(lv));
   printf("    rep_options %s fl=%s\n", side, lv);
   fflush(stdout);

   hr_op = dev->lpVtbl->CheckFeatureSupport(dev, D3D11_FEATURE_D3D11_OPTIONS, &op, (UINT)sizeof(op));
   if (FAILED(hr_op)) {
      printf("    rep_options %s D3D11_OPTIONS: query failed hr=0x%08lx\n", side, (unsigned long)hr_op);
      fflush(stdout);
   } else {
      printf("    rep_options %s D3D11_OPTIONS OutputMergerLogicOp=%d UAVOnlyRenderingForcedSampleCount=%d"
             " DiscardAPIsSeenByDriver=%d FlagsForUpdateAndCopySeenByDriver=%d\n",
             side, (int)op.OutputMergerLogicOp, (int)op.UAVOnlyRenderingForcedSampleCount,
             (int)op.DiscardAPIsSeenByDriver, (int)op.FlagsForUpdateAndCopySeenByDriver);
      printf("    rep_options %s D3D11_OPTIONS ClearView=%d CopyWithOverlap=%d ConstantBufferPartialUpdate=%d"
             " ConstantBufferOffsetting=%d\n",
             side, (int)op.ClearView, (int)op.CopyWithOverlap, (int)op.ConstantBufferPartialUpdate,
             (int)op.ConstantBufferOffsetting);
      printf("    rep_options %s D3D11_OPTIONS MapNoOverwriteOnDynamicConstantBuffer=%d"
             " MapNoOverwriteOnDynamicBufferSRV=%d MultisampleRTVWithForcedSampleCountOne=%d\n",
             side, (int)op.MapNoOverwriteOnDynamicConstantBuffer, (int)op.MapNoOverwriteOnDynamicBufferSRV,
             (int)op.MultisampleRTVWithForcedSampleCountOne);
      printf("    rep_options %s D3D11_OPTIONS SAD4ShaderInstructions=%d ExtendedDoublesShaderInstructions=%d"
             " ExtendedResourceSharing=%d\n",
             side, (int)op.SAD4ShaderInstructions, (int)op.ExtendedDoublesShaderInstructions,
             (int)op.ExtendedResourceSharing);
      fflush(stdout);
   }

   hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D11_FEATURE_THREADING, &th, (UINT)sizeof(th));
   if (FAILED(hr)) {
      printf("    rep_options %s THREADING: query failed hr=0x%08lx\n", side, (unsigned long)hr);
   } else {
      printf("    rep_options %s THREADING DriverConcurrentCreates=%d DriverCommandLists=%d\n", side,
             (int)th.DriverConcurrentCreates, (int)th.DriverCommandLists);
   }

   hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D11_FEATURE_DOUBLES, &db, (UINT)sizeof(db));
   if (FAILED(hr)) {
      printf("    rep_options %s DOUBLES: query failed hr=0x%08lx\n", side, (unsigned long)hr);
   } else {
      printf("    rep_options %s DOUBLES DoublePrecisionFloatShaderOps=%d\n", side,
             (int)db.DoublePrecisionFloatShaderOps);
   }

   hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D11_FEATURE_D3D10_X_HARDWARE_OPTIONS, &x10, (UINT)sizeof(x10));
   if (FAILED(hr)) {
      printf("    rep_options %s D3D10_X_HARDWARE_OPTIONS: query failed hr=0x%08lx\n", side, (unsigned long)hr);
   } else {
      printf("    rep_options %s D3D10_X_HARDWARE_OPTIONS"
             " ComputeShaders_Plus_RawAndStructuredBuffers_Via_Shader_4_x=%d\n",
             side, (int)x10.ComputeShaders_Plus_RawAndStructuredBuffers_Via_Shader_4_x);
   }

   hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D11_FEATURE_ARCHITECTURE_INFO, &ai, (UINT)sizeof(ai));
   if (FAILED(hr)) {
      printf("    rep_options %s ARCHITECTURE_INFO: query failed hr=0x%08lx\n", side, (unsigned long)hr);
   } else {
      printf("    rep_options %s ARCHITECTURE_INFO TileBasedDeferredRenderer=%d\n", side,
             (int)ai.TileBasedDeferredRenderer);
   }

   hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D11_FEATURE_SHADER_MIN_PRECISION_SUPPORT, &mp, (UINT)sizeof(mp));
   if (FAILED(hr)) {
      printf("    rep_options %s SHADER_MIN_PRECISION_SUPPORT: query failed hr=0x%08lx\n", side, (unsigned long)hr);
   } else {
      printf("    rep_options %s SHADER_MIN_PRECISION_SUPPORT PixelShaderMinPrecision=0x%08x"
             " AllOtherShaderStagesMinPrecision=0x%08x\n",
             side, (unsigned)mp.PixelShaderMinPrecision, (unsigned)mp.AllOtherShaderStagesMinPrecision);
   }

   hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D11_FEATURE_D3D11_OPTIONS1, &op1, (UINT)sizeof(op1));
   if (FAILED(hr)) {
      printf("    rep_options %s D3D11_OPTIONS1: query failed hr=0x%08lx\n", side, (unsigned long)hr);
   } else {
      printf("    rep_options %s D3D11_OPTIONS1 TiledResourcesTier=%d MinMaxFiltering=%d"
             " ClearViewAlsoSupportsDepthOnlyFormats=%d MapOnDefaultBuffers=%d\n",
             side, (int)op1.TiledResourcesTier, (int)op1.MinMaxFiltering, (int)op1.ClearViewAlsoSupportsDepthOnlyFormats,
             (int)op1.MapOnDefaultBuffers);
   }
   fflush(stdout);

   if (out) {
      *out = op;
   }
   return hr_op;
}

/* rep_options：两边各打印一遍。判据只落在被测侧、且只在 11_1 设备上：11.1 要求的八项必须
 * 为真。其余字段与 11_0、10_1 设备上的取值只打印，不作判据。 */
static void
t_rep_options(pdev_t *dut, pdev_t *ref)
{
   D3D11_FEATURE_DATA_D3D11_OPTIONS op;
   char det[300];
   const D3D_FEATURE_LEVEL lvl = dut->dev->lpVtbl->GetFeatureLevel(dut->dev);
   HRESULT dhr, rhr;

   g_step = "rep_options queries";
   dhr = rep_options_side("dut", dut->dev, &op);
   rhr = rep_options_side("ref", ref->dev, NULL);

   if (FAILED(dhr)) {
      snprintf(det, sizeof(det), "dut D3D11_OPTIONS query failed hr=0x%08lx", (unsigned long)dhr);
      test_skip("rep_options", det);
      return;
   }
   if (FAILED(rhr)) {
      /* 参照侧的查询失败不影响被测侧的判据，但要说明为何缺少对照 */
      fl_str(lvl, det, sizeof(det));
      printf("    NOTE: rep_options ref D3D11_OPTIONS query failed hr=0x%08lx (dut fl=%s)\n", (unsigned long)rhr, det);
      fflush(stdout);
   }
   if (lvl != D3D_FEATURE_LEVEL_11_1) {
      char lv[16];
      fl_str(lvl, lv, sizeof(lv));
      snprintf(det, sizeof(det), "dut fl=%s, printed only", lv);
      test_pass("rep_options", det);
      return;
   }

   struct {
      const char *name;
      int value;
   } req[8] = {
      { "OutputMergerLogicOp", (int)op.OutputMergerLogicOp },
      { "UAVOnlyRenderingForcedSampleCount", (int)op.UAVOnlyRenderingForcedSampleCount },
      { "ClearView", (int)op.ClearView },
      { "ConstantBufferPartialUpdate", (int)op.ConstantBufferPartialUpdate },
      { "ConstantBufferOffsetting", (int)op.ConstantBufferOffsetting },
      { "MapNoOverwriteOnDynamicConstantBuffer", (int)op.MapNoOverwriteOnDynamicConstantBuffer },
      { "MapNoOverwriteOnDynamicBufferSRV", (int)op.MapNoOverwriteOnDynamicBufferSRV },
      { "MultisampleRTVWithForcedSampleCountOne", (int)op.MultisampleRTVWithForcedSampleCountOne },
   };
   snprintf(det, sizeof(det), "dut fl=11_1:");
   for (int i = 0; i < 8; i++) {
      if (!req[i].value) {
         const size_t used = strlen(det);
         if (used < sizeof(det)) {
            snprintf(det + used, sizeof(det) - used, " %s=0", req[i].name);
         }
      }
   }
   if (strcmp(det, "dut fl=11_1:") == 0) {
      test_pass("rep_options", "dut fl=11_1, 8 required options true");
   } else {
      test_fail("rep_options", det);
   }
}

/* 没有设备时整组记 SKIP（原因由框架给出）。 */
static void
rep_skip_all(const char *why)
{
   if (probe_only_runs("rep_levels")) {
      test_skip("rep_levels", why);
   }
   if (probe_only_runs("rep_options")) {
      test_skip("rep_options", why);
   }
}

static void
t_rep_all(IDXGIAdapter1 *ad, pdev_t *dut, pdev_t *ref)
{
   static const char *const names[2] = { "rep_levels", "rep_options" };
   if (!probe_only_any(names, 2)) {
      return;
   }
   if (probe_only_runs("rep_levels")) {
      t_rep_levels(ad);
   }
   if (probe_only_runs("rep_options")) {
      t_rep_options(dut, ref);
   }
}

/* ==== -fmt：格式的解码与渲染比对 ======================================================================
 *
 * 16x16 的纹理，两边各自用同一份初值建资源，读回后逐位比对：
 *   fmt_bptc     BC6H_UF16、BC6H_SF16、BC7_UNORM、BC7_UNORM_SRGB。块数据由固定种子生成，块首只写
 *                合法模式码，避开保留模式。块压缩格式的 Load 必须按块对齐，因此四个纹素读到的是
 *                所在块首纹素的解码值。前三个格式两边逐位相同。BC7_UNORM_SRGB 的 RGB 由纹理单元
 *                按 sRGB 曲线换成线性浮点，末几位随实现不同，因此两侧各自换回 8 位码再比。
 *   fmt_16bpp    B5G6R5、B5G5R5A1、B4G4R4A4 逐纹素 Load。UNORM 的解码由各实现算，判据是两边逐位
 *                相同（不比对 CPU 算的期望值：解码的舍入方式没有规定）。
 *   fmt_16bpp_rt* 每个 16 位格式一项：清屏后画常量色的全屏三角并开 alpha 混合；另建 4 倍多重采样的
 *                同格式目标，同样画全屏三角后 ResolveSubresource。全屏三角盖满每个像素的全部采样，
 *                解析结果不依赖两边的采样位置图样。渲染与解析的读回按每字节差 ≤ 1 比。
 * 格式支持位在参照侧缺时整项记 SKIP（WARP 不报该能力时无从比对），在被测侧缺时记 FAIL 并写出缺的位。
 */

#define FMT_W 16u
#define FMT_H 16u
#define FMT_TEXELS (FMT_W * FMT_H)
#define FMT_BC_BYTES (FMT_W / 4u * FMT_H / 4u * 16u)

/* 纹理初值：四个 BC 格式各 256 字节（16 个块 × 16 字节），三个 16 位格式各 256 个纹素 */
static uint8_t g_fmt_bc_data[4][FMT_BC_BYTES];
static uint16_t g_fmt_16_data[3][FMT_TEXELS];

/* xorshift32：固定种子、不依赖平台，两边与两次运行拿到同一份数据 */
static uint32_t
fmt_rand(uint32_t *s)
{
   uint32_t x = *s;
   x ^= x << 13;
   x ^= x >> 17;
   x ^= x << 5;
   *s = x;
   return x;
}

/* 生成一张 16x16 的块压缩纹理初值。块首几位是模式：BC6H 用五个位的模式码（14 个合法值），BC7 用
 * 前导 0 之后的那一位；块内其余位任意取值都是合法的，因此只钉模式、其余填伪随机字节。 */
static void
fmt_bc_fill(uint8_t *out, uint32_t seed, int bc6h)
{
   static const uint8_t bc6h_modes[14] = { 0x00, 0x01, 0x02, 0x03, 0x06, 0x07,
                                           0x0A, 0x0B, 0x0E, 0x0F, 0x12, 0x16, 0x1A, 0x1E };
   const unsigned blocks = FMT_W / 4u * FMT_H / 4u;
   uint32_t s = seed;
   for (unsigned b = 0; b < blocks; b++) {
      uint8_t *blk = out + (size_t)b * 16u;
      for (unsigned i = 0; i < 16u; i++) {
         blk[i] = (uint8_t)(fmt_rand(&s) >> 24);
      }
      if (bc6h) {
         blk[0] = (uint8_t)((blk[0] & 0xE0u) | bc6h_modes[b % 14u]);
      } else {
         blk[0] = (uint8_t)(1u << (b % 8u));
      }
   }
}

/* 生成一张 16x16 的 16 位格式纹理初值：前两个纹素取满量程的两端，其余填伪随机值。 */
static void
fmt_16_fill(uint16_t *out, uint32_t seed)
{
   uint32_t s = seed;
   out[0] = 0x0000u;
   out[1] = 0xFFFFu;
   for (unsigned i = 2; i < FMT_TEXELS; i++) {
      out[i] = (uint16_t)(fmt_rand(&s) >> 16);
   }
}

typedef struct {
   DXGI_FORMAT fmt;
   const char *name;
   int bc;            /* 1 = 块压缩：Load 按 4x4 块对齐 */
   const void *init;  /* 纹理初值 */
   UINT pitch;        /* 初值的行距（字节） */
   D3D_FEATURE_LEVEL min_fl; /* 该格式要求的最低功能等级；0 = 任何等级都要求 */
   int srgb;          /* 1：RGB 按 sRGB 曲线换回 8 位码再比，alpha 按 UNORM 8 位码比 */
} fmt_load_case_t;

/* B4G4R4A4 是 11.1 新增的格式，设备只在 11_x 上回答它；被测设备低于这个等级时该格式不参与比对 */
static const fmt_load_case_t g_fmt_load_cases[7] = {
   { DXGI_FORMAT_BC6H_UF16, "BC6H_UF16", 1, g_fmt_bc_data[0], FMT_BC_BYTES / (FMT_H / 4u), 0, 0 },
   { DXGI_FORMAT_BC6H_SF16, "BC6H_SF16", 1, g_fmt_bc_data[1], FMT_BC_BYTES / (FMT_H / 4u), 0, 0 },
   { DXGI_FORMAT_BC7_UNORM, "BC7_UNORM", 1, g_fmt_bc_data[2], FMT_BC_BYTES / (FMT_H / 4u), 0, 0 },
   { DXGI_FORMAT_BC7_UNORM_SRGB, "BC7_UNORM_SRGB", 1, g_fmt_bc_data[3], FMT_BC_BYTES / (FMT_H / 4u), 0, 1 },
   { DXGI_FORMAT_B5G6R5_UNORM, "B5G6R5", 0, g_fmt_16_data[0], FMT_W * 2u, 0, 0 },
   { DXGI_FORMAT_B5G5R5A1_UNORM, "B5G5R5A1", 0, g_fmt_16_data[1], FMT_W * 2u, 0, 0 },
   { DXGI_FORMAT_B4G4R4A4_UNORM, "B4G4R4A4", 0, g_fmt_16_data[2], FMT_W * 2u, D3D_FEATURE_LEVEL_11_1, 0 },
};

typedef struct {
   DXGI_FORMAT fmt;
   const char *name;
   const char *item;
   D3D_FEATURE_LEVEL min_fl; /* 该格式要求的最低功能等级；0 = 任何等级都要求 */
} fmt_rt_case_t;

/* B4G4R4A4 是 11.1 新增的格式，渲染目标位只在 11_1 上要求；低于这个等级时不比对 */
static const fmt_rt_case_t g_fmt_rt_cases[3] = {
   { DXGI_FORMAT_B5G6R5_UNORM, "B5G6R5", "fmt_16bpp_rt565", 0 },
   { DXGI_FORMAT_B5G5R5A1_UNORM, "B5G5R5A1", "fmt_16bpp_rt5551", 0 },
   { DXGI_FORMAT_B4G4R4A4_UNORM, "B4G4R4A4", "fmt_16bpp_rt4444", D3D_FEATURE_LEVEL_11_1 },
};

/* 四个字节码：两个读纹理的计算着色器，与画全屏三角的顶点、像素着色器（顶点用 SV_VertexID，
 * 与框架的 smoke_draw 同一做法，不绑顶点缓冲） */
#define HLSL_FMT_BC_LOAD                                                                                              \
   "Texture2D<float4> g_tex : register(t0);\n"                                                                        \
   "RWStructuredBuffer<float4> g_out : register(u0);\n"                                                               \
   "[numthreads(16,16,1)]\n"                                                                                          \
   "void fmt_bc_load(uint3 dtid : SV_DispatchThreadID) {\n"                                                            \
   "  uint2 blk = uint2(dtid.x & ~3u, dtid.y & ~3u);\n"                                                                \
   "  g_out[dtid.x + dtid.y * 16u] = g_tex.Load(int3(blk, 0));\n"                                                     \
   "}\n"

#define HLSL_FMT_16_LOAD                                                                                              \
   "Texture2D<float4> g_tex : register(t0);\n"                                                                        \
   "RWStructuredBuffer<float4> g_out : register(u0);\n"                                                               \
   "[numthreads(16,16,1)]\n"                                                                                          \
   "void fmt_16_load(uint3 dtid : SV_DispatchThreadID) {\n"                                                            \
   "  g_out[dtid.x + dtid.y * 16u] = g_tex.Load(int3(dtid.xy, 0));\n"                                                 \
   "}\n"

#define HLSL_FMT_VS                                                                                                   \
   "float4 fmt_vs(uint id : SV_VertexID) : SV_Position {\n"                                                           \
   "  float2 v = float2(id == 1 ? 3.0f : -1.0f, id == 2 ? 3.0f : -1.0f);\n"                                           \
   "  return float4(v, 0.0f, 1.0f);\n}\n"

#define HLSL_FMT_PS                                                                                                   \
   "float4 fmt_ps() : SV_Target {\n"                                                                                  \
   "  return float4(0.375f, 0.25f, 0.875f, 0.75f);\n}\n"

/* 像素着色器常量与两处清屏色：各通道乘满量程（5、6、4、1 位）后都不在半格上，UNORM 的换算方向不影响
 * 期望值。HLSL_FMT_PS 的颜色与 g_fmt_ps_color 必须相同。 */
static const float g_fmt_ps_color[4] = { 0.375f, 0.25f, 0.875f, 0.75f };
static const float g_fmt_blend_clear[4] = { 0.0f, 0.5f, 0.25f, 1.0f };
static const float g_fmt_msaa_clear[4] = { 0.125f, 0.25f, 0.5f, 1.0f };

static ID3DBlob *g_fmt_bc_load, *g_fmt_16_load, *g_fmt_vs, *g_fmt_ps;

/* 当前负载用的格式小标：负载函数只收 pdev_t，与框架的 g_typed_cur 同一做法（探针单线程） */
static int g_fmt_load_cur;
static int g_fmt_rt_cur;

static void
fmt_prepare_data(void)
{
   fmt_bc_fill(g_fmt_bc_data[0], 0x9E3779B9u, 1);
   fmt_bc_fill(g_fmt_bc_data[1], 0x85EBCA6Bu, 1);
   fmt_bc_fill(g_fmt_bc_data[2], 0xC2B2AE35u, 0);
   fmt_bc_fill(g_fmt_bc_data[3], 0x27D4EB2Fu, 0);
   fmt_16_fill(g_fmt_16_data[0], 0x165667B1u);
   fmt_16_fill(g_fmt_16_data[1], 0xD3A2646Cu);
   fmt_16_fill(g_fmt_16_data[2], 0xFD7046C5u);
}

/* 建一张 16x16 的纹理；init 给定时按 pitch 拷初值 */
static ID3D11Texture2D *
fmt_mk_tex(pdev_t *d, DXGI_FORMAT fmt, UINT samples, UINT bind, const void *init, UINT pitch, HRESULT *err)
{
   D3D11_TEXTURE2D_DESC td;
   memset(&td, 0, sizeof(td));
   td.Width = FMT_W;
   td.Height = FMT_H;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = fmt;
   td.SampleDesc.Count = samples;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = bind;
   D3D11_SUBRESOURCE_DATA srd;
   memset(&srd, 0, sizeof(srd));
   srd.pSysMem = init;
   srd.SysMemPitch = pitch;
   ID3D11Texture2D *tex = NULL;
   *err = d->dev->lpVtbl->CreateTexture2D(d->dev, &td, init ? &srd : NULL, &tex);
   if (FAILED(*err)) {
      return NULL;
   }
   return tex;
}

/* 采样负载：建纹理与 SRV，计算着色器把每个纹素的解码值写进 float4 缓冲，交给框架读回 */
static int
work_fmt_load(pdev_t *d, pwork_out_t *out, HRESULT *err)
{
   const fmt_load_case_t *c = &g_fmt_load_cases[g_fmt_load_cur];
   ID3D11Texture2D *tex = NULL;
   ID3D11ShaderResourceView *srv = NULL;
   ID3D11Buffer *outb = NULL;
   ID3D11UnorderedAccessView *uav = NULL;
   ID3D11ComputeShader *cs = NULL;

   tex = fmt_mk_tex(d, c->fmt, 1, D3D11_BIND_SHADER_RESOURCE, c->init, c->pitch, err);
   if (!tex) {
      goto fail;
   }
   *err = d->dev->lpVtbl->CreateShaderResourceView(d->dev, (ID3D11Resource *)tex, NULL, &srv);
   if (FAILED(*err) || !srv) {
      goto fail;
   }
   outb = mk_buffer(d, FMT_TEXELS * 16u, D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 16, NULL,
                    err);
   if (!outb) {
      goto fail;
   }
   uav = mk_uav_struct(d, outb, FMT_TEXELS, err);
   if (!uav) {
      goto fail;
   }
   cs = mk_cs(d, c->bc ? g_fmt_bc_load : g_fmt_16_load, err);
   if (!cs) {
      goto fail;
   }
   d->ctx->lpVtbl->CSSetShaderResources(d->ctx, 0, 1, &srv);
   d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, 1, &uav, NULL);
   d->ctx->lpVtbl->CSSetShader(d->ctx, cs, NULL, 0);
   d->ctx->lpVtbl->Dispatch(d->ctx, 1, 1, 1);
   cs_unbind_all(d);
   cs->lpVtbl->Release(cs);
   uav->lpVtbl->Release(uav);
   srv->lpVtbl->Release(srv);
   tex->lpVtbl->Release(tex);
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
   if (srv) {
      srv->lpVtbl->Release(srv);
   }
   if (tex) {
      tex->lpVtbl->Release(tex);
   }
   return 0;
}

/* 渲染负载的公共部分：建光栅状态（不剔除，三角绕序不进判据）与全屏三角的顶点、像素着色器 */
static int
fmt_mk_draw_state(pdev_t *d, ID3D11RasterizerState **prs, ID3D11VertexShader **pvs, ID3D11PixelShader **pps,
                  HRESULT *err)
{
   D3D11_RASTERIZER_DESC rd;
   memset(&rd, 0, sizeof(rd));
   rd.FillMode = D3D11_FILL_SOLID;
   rd.CullMode = D3D11_CULL_NONE;
   rd.DepthClipEnable = TRUE;
   *err = d->dev->lpVtbl->CreateRasterizerState(d->dev, &rd, prs);
   if (FAILED(*err) || !*prs) {
      return 0;
   }
   *err = d->dev->lpVtbl->CreateVertexShader(d->dev, g_fmt_vs->lpVtbl->GetBufferPointer(g_fmt_vs),
                                             g_fmt_vs->lpVtbl->GetBufferSize(g_fmt_vs), NULL, pvs);
   if (FAILED(*err) || !*pvs) {
      return 0;
   }
   *err = d->dev->lpVtbl->CreatePixelShader(d->dev, g_fmt_ps->lpVtbl->GetBufferPointer(g_fmt_ps),
                                            g_fmt_ps->lpVtbl->GetBufferSize(g_fmt_ps), NULL, pps);
   if (FAILED(*err) || !*pps) {
      return 0;
   }
   return 1;
}

/* 清屏后画常量色的全屏三角，开 SRC_ALPHA/INV_SRC_ALPHA 的 alpha 混合：像素着色器输出 (0.375, 0.25, 0.875, 0.75)
 * 时颜色按 0.75×源 + 0.25×目标、alpha 按 源α + 0.25×目标α 算。清屏色取 (0, 0.5, 0.25, 1)，与输出不同的通道都参与换算。 */
static int
work_fmt_blend(pdev_t *d, pwork_out_t *out, HRESULT *err)
{
   const fmt_rt_case_t *c = &g_fmt_rt_cases[g_fmt_rt_cur];
   ID3D11Texture2D *tex = NULL;
   ID3D11RenderTargetView *rtv = NULL;
   ID3D11RasterizerState *rs = NULL;
   ID3D11VertexShader *vs = NULL;
   ID3D11PixelShader *ps = NULL;
   ID3D11BlendState *bs = NULL;

   tex = fmt_mk_tex(d, c->fmt, 1, D3D11_BIND_RENDER_TARGET, NULL, 0, err);
   if (!tex) {
      goto fail;
   }
   *err = d->dev->lpVtbl->CreateRenderTargetView(d->dev, (ID3D11Resource *)tex, NULL, &rtv);
   if (FAILED(*err) || !rtv) {
      goto fail;
   }
   if (!fmt_mk_draw_state(d, &rs, &vs, &ps, err)) {
      goto fail;
   }
   {
      D3D11_BLEND_DESC bd;
      memset(&bd, 0, sizeof(bd));
      bd.RenderTarget[0].BlendEnable = TRUE;
      bd.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
      bd.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
      bd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
      bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
      bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
      bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
      bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
      *err = d->dev->lpVtbl->CreateBlendState(d->dev, &bd, &bs);
      if (FAILED(*err) || !bs) {
         goto fail;
      }
   }
   {
      const float *clear = g_fmt_blend_clear;
      const float ones[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
      const D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)FMT_W, (float)FMT_H, 0.0f, 1.0f };
      d->ctx->lpVtbl->ClearRenderTargetView(d->ctx, rtv, clear);
      d->ctx->lpVtbl->RSSetState(d->ctx, rs);
      d->ctx->lpVtbl->RSSetViewports(d->ctx, 1, &vp);
      d->ctx->lpVtbl->OMSetRenderTargets(d->ctx, 1, &rtv, NULL);
      d->ctx->lpVtbl->OMSetBlendState(d->ctx, bs, ones, 0xFFFFFFFFu);
      d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      d->ctx->lpVtbl->VSSetShader(d->ctx, vs, NULL, 0);
      d->ctx->lpVtbl->PSSetShader(d->ctx, ps, NULL, 0);
      d->ctx->lpVtbl->Draw(d->ctx, 3, 0);
   }
   bs->lpVtbl->Release(bs);
   ps->lpVtbl->Release(ps);
   vs->lpVtbl->Release(vs);
   rs->lpVtbl->Release(rs);
   rtv->lpVtbl->Release(rtv);
   out->res = (ID3D11Resource *)tex;
   out->kind = 1;
   return 1;
fail:
   if (bs) {
      bs->lpVtbl->Release(bs);
   }
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (rs) {
      rs->lpVtbl->Release(rs);
   }
   if (rtv) {
      rtv->lpVtbl->Release(rtv);
   }
   if (tex) {
      tex->lpVtbl->Release(tex);
   }
   return 0;
}

/* 4 倍多重采样的同格式目标：清屏后画同一个全屏三角，再 ResolveSubresource 到单采样目标。
 * 全屏三角盖住每个像素的全部采样，解析结果与采样位置图样无关，两边的字节差只来自颜色换算。 */
static int
work_fmt_msaa(pdev_t *d, pwork_out_t *out, HRESULT *err)
{
   const fmt_rt_case_t *c = &g_fmt_rt_cases[g_fmt_rt_cur];
   ID3D11Texture2D *msaa = NULL;
   ID3D11Texture2D *res = NULL;
   ID3D11RenderTargetView *rtv = NULL;
   ID3D11RasterizerState *rs = NULL;
   ID3D11VertexShader *vs = NULL;
   ID3D11PixelShader *ps = NULL;

   msaa = fmt_mk_tex(d, c->fmt, 4, D3D11_BIND_RENDER_TARGET, NULL, 0, err);
   if (!msaa) {
      goto fail;
   }
   res = fmt_mk_tex(d, c->fmt, 1, 0, NULL, 0, err);
   if (!res) {
      goto fail;
   }
   *err = d->dev->lpVtbl->CreateRenderTargetView(d->dev, (ID3D11Resource *)msaa, NULL, &rtv);
   if (FAILED(*err) || !rtv) {
      goto fail;
   }
   if (!fmt_mk_draw_state(d, &rs, &vs, &ps, err)) {
      goto fail;
   }
   {
      const float *clear = g_fmt_msaa_clear;
      const D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)FMT_W, (float)FMT_H, 0.0f, 1.0f };
      d->ctx->lpVtbl->ClearRenderTargetView(d->ctx, rtv, clear);
      d->ctx->lpVtbl->RSSetState(d->ctx, rs);
      d->ctx->lpVtbl->RSSetViewports(d->ctx, 1, &vp);
      d->ctx->lpVtbl->OMSetRenderTargets(d->ctx, 1, &rtv, NULL);
      /* 缺省混合状态：工作项之间共用同一台设备上下文，上一项的混合状态会留下来（WARP 实测），
       * 这一项要的是不混合的直接写入 */
      d->ctx->lpVtbl->OMSetBlendState(d->ctx, NULL, NULL, 0xFFFFFFFFu);
      d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      d->ctx->lpVtbl->VSSetShader(d->ctx, vs, NULL, 0);
      d->ctx->lpVtbl->PSSetShader(d->ctx, ps, NULL, 0);
      d->ctx->lpVtbl->Draw(d->ctx, 3, 0);
      d->ctx->lpVtbl->ResolveSubresource(d->ctx, (ID3D11Resource *)res, 0, (ID3D11Resource *)msaa, 0, c->fmt);
   }
   ps->lpVtbl->Release(ps);
   vs->lpVtbl->Release(vs);
   rs->lpVtbl->Release(rs);
   rtv->lpVtbl->Release(rtv);
   msaa->lpVtbl->Release(msaa);
   out->res = (ID3D11Resource *)res;
   out->kind = 1;
   return 1;
fail:
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (rs) {
      rs->lpVtbl->Release(rs);
   }
   if (rtv) {
      rtv->lpVtbl->Release(rtv);
   }
   if (res) {
      res->lpVtbl->Release(res);
   }
   if (msaa) {
      msaa->lpVtbl->Release(msaa);
   }
   return 0;
}

/* 本文件用到的格式支持位的缺失项写成 "RENDERTARGET|BLENDABLE" 这样的串 */
static void
fmt_missing_bits_str(UINT bits, char *out, size_t outsz)
{
   static const struct {
      UINT bit;
      const char *name;
   } tab[4] = {
      { D3D11_FORMAT_SUPPORT_TEXTURE2D, "TEXTURE2D" },
      { D3D11_FORMAT_SUPPORT_RENDER_TARGET, "RENDERTARGET" },
      { D3D11_FORMAT_SUPPORT_BLENDABLE, "BLENDABLE" },
      { D3D11_FORMAT_SUPPORT_MULTISAMPLE_RENDERTARGET, "MULTISAMPLE_RENDERTARGET" },
   };
   size_t used = 0;
   out[0] = '\0';
   for (int i = 0; i < 4; i++) {
      if ((bits & tab[i].bit) == 0 && used < outsz) {
         used += (size_t)snprintf(out + used, outsz - used, "%s%s", used ? "|" : "", tab[i].name);
      }
   }
}

/* 查一个格式在一边的支持位；查询失败返回 0，*bits 置 0 */
static int
fmt_query_bits(pdev_t *d, DXGI_FORMAT fmt, UINT *bits, HRESULT *hr)
{
   *bits = 0;
   *hr = d->dev->lpVtbl->CheckFormatSupport(d->dev, fmt, bits);
   return SUCCEEDED(*hr);
}

/* 打出一边的头四个纹素（float4），供不一致时对照 */
static void
fmt_print_texels(const char *side, const uint8_t *data)
{
   printf(" %s=", side);
   for (int t = 0; t < 4; t++) {
      float f[4];
      memcpy(f, data + (size_t)t * 16u, sizeof(f));
      printf("(%g %g %g %g)", (double)f[0], (double)f[1], (double)f[2], (double)f[3]);
   }
}

/* 两幅纹理逐行按字节容差比：STAGING 的行距是实现定的，两边可能不同；pos 折算成紧凑布局的字节
 * 下标。bpp 是一个纹素的字节数。返回 0 = 不一致（r 里是首处）或行距不够。 */
static int
fmt_cmp_rows(const rb_t *a, const rb_t *b, unsigned bpp, unsigned tol, cmp_t *r)
{
   memset(r, 0, sizeof(*r));
   r->ok = 1;
   if (a->row_pitch < (SIZE_T)FMT_W * bpp || b->row_pitch < (SIZE_T)FMT_W * bpp ||
       a->size < a->row_pitch * FMT_H || b->size < b->row_pitch * FMT_H) {
      r->ok = 0;
      return 0;
   }
   for (uint32_t y = 0; y < FMT_H; y++) {
      cmp_t rr;
      cmp_bytes_tol(a->data + (SIZE_T)y * a->row_pitch, b->data + (SIZE_T)y * b->row_pitch, (SIZE_T)FMT_W * bpp, tol,
                    &rr);
      if (!rr.ok) {
         *r = rr;
         r->pos = (SIZE_T)y * FMT_W * bpp + rr.pos;
         return 0;
      }
   }
   return 1;
}

/* [0,1] 的颜色换算成给定位数的 UNORM 整数：四舍五入。调用处给的取值都不在半格上。 */
static uint16_t
fmt_unorm_bits(float v, unsigned bits)
{
   const float maxv = (float)((1u << bits) - 1u);
   float c = v * maxv;
   if (c < 0.0f) {
      c = 0.0f;
   }
   if (c > maxv) {
      c = maxv;
   }
   return (uint16_t)(c + 0.5f);
}

/* 把一个 RGBA 颜色按 16 位格式的位布局打包：三个格式的低位都是 B */
static uint16_t
fmt_pack_16bpp(DXGI_FORMAT fmt, const float c[4])
{
   switch (fmt) {
   case DXGI_FORMAT_B5G6R5_UNORM:
      return (uint16_t)((fmt_unorm_bits(c[0], 5u) << 11) | (fmt_unorm_bits(c[1], 6u) << 5) |
                        fmt_unorm_bits(c[2], 5u));
   case DXGI_FORMAT_B5G5R5A1_UNORM:
      return (uint16_t)((fmt_unorm_bits(c[3], 1u) << 15) | (fmt_unorm_bits(c[0], 5u) << 10) |
                        (fmt_unorm_bits(c[1], 5u) << 5) | fmt_unorm_bits(c[2], 5u));
   case DXGI_FORMAT_B4G4R4A4_UNORM:
      return (uint16_t)((fmt_unorm_bits(c[3], 4u) << 12) | (fmt_unorm_bits(c[0], 4u) << 8) |
                        (fmt_unorm_bits(c[1], 4u) << 4) | fmt_unorm_bits(c[2], 4u));
   default:
      return 0;
   }
}

/* 整幅渲染结果对 CPU 算的期望值比：颜色是常量，每个纹素同一个值；按 16 位小端写成行，
 * 逐行按字节容差比。这一遍抓"两边都错"（例如绘制没落地、整张停在清屏色）。 */
static int
fmt_cmp_expect(const rb_t *got, DXGI_FORMAT fmt, const float c[4], unsigned tol, cmp_t *r)
{
   uint8_t row[FMT_W * 2u];
   const uint16_t v = fmt_pack_16bpp(fmt, c);
   memset(r, 0, sizeof(*r));
   r->ok = 1;
   for (unsigned x = 0; x < FMT_W; x++) {
      row[x * 2u] = (uint8_t)(v & 0xFFu);
      row[x * 2u + 1u] = (uint8_t)(v >> 8);
   }
   if (got->row_pitch < sizeof(row) || got->size < got->row_pitch * FMT_H) {
      r->ok = 0;
      return 0;
   }
   for (uint32_t y = 0; y < FMT_H; y++) {
      cmp_t rr;
      cmp_bytes_tol(got->data + (SIZE_T)y * got->row_pitch, row, sizeof(row), tol, &rr);
      if (!rr.ok) {
         *r = rr;
         r->pos = (SIZE_T)y * FMT_W * 2u + rr.pos;
         return 0;
      }
   }
   return 1;
}

/* 线性浮点换回 8 位码，四舍五入。srgb_curve 为 1 时走 sRGB 逆曲线（BC7_UNORM_SRGB 的 RGB：
 * 不大于 0.0031308 乘 12.92，否则 1.055×线性的 1/2.4 次方再减 0.055）。alpha 是 UNORM，
 * 不走这条曲线，按满量程四舍五入。NaN 记 -1，两侧都是 NaN 时码相同。 */
static int
fmt_code8(float v, int srgb_curve)
{
   const double c = (double)v;
   double enc;
   if (c != c) {
      return -1;
   }
   if (c <= 0.0) {
      return 0;
   }
   if (c >= 1.0) {
      return 255;
   }
   if (srgb_curve) {
      if (c <= 0.0031308) {
         enc = 12.92 * c;
      } else {
         enc = 1.055 * pow(c, 1.0 / 2.4) - 0.055;
      }
   } else {
      enc = c;
   }
   if (enc <= 0.0) {
      return 0;
   }
   if (enc >= 1.0) {
      return 255;
   }
   return (int)(enc * 255.0 + 0.5);
}

/* 开发板实测的 BC7_UNORM_SRGB 块首纹素：本侧 (0.0307692, 0.577534, 0.165079, 1)，参照
 * (0.0307135, 0.577581, 0.165132, 1)。WARP 对 WARP 时两侧浮点相同，看不出末几位不同时是否仍通过。
 * 用这两组浮点走现有的 fmt_code8 与 fmt_cmp_srgb_codes：两侧 8 位码都应是 49、200、113、255，且比对通过。
 * 失败时 det 写出两侧的码，调用方让这次探针失败。 */
static int fmt_cmp_srgb_codes(const uint8_t *dut, const uint8_t *ref, const fmt_load_case_t *c, char *det, size_t detn);

static int
fmt_srgb_board_selfcheck(const fmt_load_case_t *c, char *det, size_t detn)
{
   static const float dut_v[4] = { 0.0307692f, 0.577534f, 0.165079f, 1.0f };
   static const float ref_v[4] = { 0.0307135f, 0.577581f, 0.165132f, 1.0f };
   static const int want[4] = { 49, 200, 113, 255 };
   static uint8_t dut[FMT_TEXELS * 16u], ref[FMT_TEXELS * 16u];
   int ac[4], bc[4], bad = 0;

   for (int ch = 0; ch < 4; ch++) {
      ac[ch] = fmt_code8(dut_v[ch], ch < 3);
      bc[ch] = fmt_code8(ref_v[ch], ch < 3);
      if (ac[ch] != want[ch] || bc[ch] != want[ch]) {
         bad = 1;
      }
   }
   if (bad) {
      snprintf(det, detn, "srgb selfcheck codes dut %d %d %d %d ref %d %d %d %d", ac[0], ac[1], ac[2], ac[3], bc[0],
               bc[1], bc[2], bc[3]);
      return 0;
   }
   for (unsigned i = 0; i < FMT_TEXELS; i++) {
      memcpy(dut + (size_t)i * 16u, dut_v, sizeof(dut_v));
      memcpy(ref + (size_t)i * 16u, ref_v, sizeof(ref_v));
   }
   return fmt_cmp_srgb_codes(dut, ref, c, det, detn);
}

/* sRGB 格式：四个通道的 8 位码都相同才通过。不同时把两侧的浮点与码写进 det。返回 1 表示相同。
 * 进入比对前先用开发板实测的两侧浮点自查一次换算与比对。 */
static int
fmt_cmp_srgb_codes(const uint8_t *dut, const uint8_t *ref, const fmt_load_case_t *c, char *det, size_t detn)
{
   static int board_checked = 0;
   if (!board_checked) {
      board_checked = 1;
      if (!fmt_srgb_board_selfcheck(c, det, detn)) {
         return 0;
      }
   }
   for (size_t i = 0; i < FMT_TEXELS; i++) {
      float a[4], b[4];
      int ac[4], bc[4];
      int same = 1;
      memcpy(a, dut + i * 16u, sizeof(a));
      memcpy(b, ref + i * 16u, sizeof(b));
      for (int ch = 0; ch < 4; ch++) {
         const int curve = (ch < 3) ? 1 : 0;
         ac[ch] = fmt_code8(a[ch], curve);
         bc[ch] = fmt_code8(b[ch], curve);
         if (ac[ch] != bc[ch]) {
            same = 0;
         }
      }
      if (!same) {
         const unsigned x = (unsigned)(i % FMT_W);
         const unsigned y = (unsigned)(i / FMT_W);
         snprintf(det, detn,
                  "%s texel %zu (x=%u y=%u block=%u) dut (%g %g %g %g) codes %d %d %d %d, "
                  "ref (%g %g %g %g) codes %d %d %d %d",
                  c->name, i, x, y, (y / 4u) * (FMT_W / 4u) + x / 4u, (double)a[0], (double)a[1], (double)a[2],
                  (double)a[3], ac[0], ac[1], ac[2], ac[3], (double)b[0], (double)b[1], (double)b[2], (double)b[3],
                  bc[0], bc[1], bc[2], bc[3]);
         return 0;
      }
   }
   return 1;
}

/* 采样项：先查两边每个格式的支持位并打印。参照侧缺位记 SKIP（无从比对）；被测侧缺位记 FAIL，但该格式
 * 要求的功能等级高于被测设备等级时不要求它，打一行 NOTE 后不参与比对（B4G4R4A4 只在 11_x 上回答）。
 * 剩下的格式逐个运行一遍并比对解码值。first/n 指 g_fmt_load_cases 里这一段（BC 四个或 16 位三个）。 */
static void
t_fmt_load(const char *item, pdev_t *dut, pdev_t *ref, int first, int n)
{
   const UINT need = D3D11_FORMAT_SUPPORT_TEXTURE2D;
   const D3D_FEATURE_LEVEL dlvl = dut->dev->lpVtbl->GetFeatureLevel(dut->dev);
   char det[512], dut_why[160] = "", ref_why[160] = "";
   int dut_short = 0, ref_short = 0, avail[7] = { 0, 0, 0, 0, 0, 0, 0 };

   for (int i = first; i < first + n; i++) {
      const fmt_load_case_t *c = &g_fmt_load_cases[i];
      UINT dbits = 0, rbits = 0;
      HRESULT dhr = S_OK, rhr = S_OK;
      char dmiss[96], rmiss[96];
      const int dok = fmt_query_bits(dut, c->fmt, &dbits, &dhr);
      const int rok = fmt_query_bits(ref, c->fmt, &rbits, &rhr);
      fmt_missing_bits_str(dbits, dmiss, sizeof(dmiss));
      fmt_missing_bits_str(rbits, rmiss, sizeof(rmiss));
      printf("    %s support %-13s dut=0x%08x ref=0x%08x\n", item, c->name, dbits, rbits);
      fflush(stdout);
      avail[i] = 1;
      if (!dok || (dbits & need) != need) {
         avail[i] = 0;
         if (c->min_fl != 0 && dlvl < c->min_fl) {
            char dl[16], ml[16];
            fl_str(dlvl, dl, sizeof(dl));
            fl_str(c->min_fl, ml, sizeof(ml));
            printf("    NOTE: %s %s not compared: dut level %s, format required from %s\n", item, c->name, dl, ml);
            fflush(stdout);
         } else if (!dut_short) {
            if (!dok) {
               snprintf(dut_why, sizeof(dut_why), "dut %s CheckFormatSupport hr=0x%08lx", c->name,
                        (unsigned long)dhr);
            } else {
               snprintf(dut_why, sizeof(dut_why), "dut %s lacks %s (bits=0x%08x)", c->name, dmiss, dbits);
            }
            dut_short = 1;
         }
      }
      if (!rok || (rbits & need) != need) {
         if (!ref_short) {
            if (!rok) {
               snprintf(ref_why, sizeof(ref_why), "ref %s CheckFormatSupport hr=0x%08lx", c->name,
                        (unsigned long)rhr);
            } else {
               snprintf(ref_why, sizeof(ref_why), "ref %s lacks %s (bits=0x%08x)", c->name, rmiss, rbits);
            }
            ref_short = 1;
         }
      }
   }
   if (ref_short) {
      test_skip(item, ref_why);
      return;
   }
   if (dut_short) {
      test_fail(item, dut_why);
      return;
   }

   int compared = 0, srgb_n = 0;
   for (int i = first; i < first + n; i++) {
      const fmt_load_case_t *c = &g_fmt_load_cases[i];
      rb_t a, b;
      cmp_t r;
      if (!avail[i]) {
         continue;
      }
      compared++;
      g_fmt_load_cur = i;
      if (!run_both(dut, ref, item, work_fmt_load, &a, &b)) {
         return;
      }
      printf("    %s %-13s texel[0..3]", item, c->name);
      fmt_print_texels("dut", a.data);
      fmt_print_texels("ref", b.data);
      printf("\n");
      fflush(stdout);
      if (a.size != FMT_TEXELS * 16u || b.size != FMT_TEXELS * 16u) {
         snprintf(det, sizeof(det), "%s size dut=%llu ref=%llu, want %u", c->name, (unsigned long long)a.size,
                  (unsigned long long)b.size, (unsigned)(FMT_TEXELS * 16u));
         test_fail(item, det);
         free(a.data);
         free(b.data);
         return;
      }
      if (c->srgb) {
         srgb_n++;
         if (!fmt_cmp_srgb_codes(a.data, b.data, c, det, sizeof(det))) {
            test_fail(item, det);
            free(a.data);
            free(b.data);
            return;
         }
      } else {
         cmp_bytes(a.data, b.data, FMT_TEXELS * 16u, &r);
         if (!r.ok) {
            const size_t idx = r.pos / 16u;
            const unsigned x = (unsigned)(idx % FMT_W), y = (unsigned)(idx / FMT_W);
            if (c->bc) {
               snprintf(det, sizeof(det), "%s texel %zu (x=%u y=%u block=%u) byte %zu: got 0x%02x want 0x%02x", c->name,
                        idx, x, y, (y / 4u) * (FMT_W / 4u) + x / 4u, r.pos, (unsigned)r.got, (unsigned)r.want);
            } else {
               snprintf(det, sizeof(det), "%s texel %zu (x=%u y=%u) byte %zu: got 0x%02x want 0x%02x", c->name, idx, x,
                        y, r.pos, (unsigned)r.got, (unsigned)r.want);
            }
            test_fail(item, det);
            free(a.data);
            free(b.data);
            return;
         }
      }
      free(a.data);
      free(b.data);
   }
   if (compared == 0) {
      test_skip(item, "no format available on this device level");
      return;
   }
   if (srgb_n > 0) {
      snprintf(det, sizeof(det), "%d formats bitwise identical, %d sRGB format matched by 8-bit codes",
               compared - srgb_n, srgb_n);
   } else {
      snprintf(det, sizeof(det), "%d formats x 256 texels bitwise identical", compared);
   }
   test_pass(item, det);
}

/* 渲染项：清屏加混合、4 倍多重采样解析各比对一次，每字节容差 1。格式支持位按整项要求；格式要求的
 * 最低等级高于被测设备等级时不作要求，打一行 NOTE 后记 SKIP（B4G4R4A4 只在 11_1 上要求渲染目标位）。 */
static void
t_fmt_rt(pdev_t *dut, pdev_t *ref, int idx)
{
   const fmt_rt_case_t *c = &g_fmt_rt_cases[idx];
   const UINT need = D3D11_FORMAT_SUPPORT_RENDER_TARGET | D3D11_FORMAT_SUPPORT_BLENDABLE |
                     D3D11_FORMAT_SUPPORT_MULTISAMPLE_RENDERTARGET;
   const D3D_FEATURE_LEVEL dlvl = dut->dev->lpVtbl->GetFeatureLevel(dut->dev);
   UINT dbits = 0, rbits = 0;
   HRESULT dhr = S_OK, rhr = S_OK;
   char det[260], dmiss[96], rmiss[96];
   const int dok = fmt_query_bits(dut, c->fmt, &dbits, &dhr);
   const int rok = fmt_query_bits(ref, c->fmt, &rbits, &rhr);
   rb_t a, b;
   cmp_t r;

   fmt_missing_bits_str(dbits, dmiss, sizeof(dmiss));
   fmt_missing_bits_str(rbits, rmiss, sizeof(rmiss));
   printf("    %s support %-8s dut=0x%08x ref=0x%08x\n", c->item, c->name, dbits, rbits);
   fflush(stdout);
   if (c->min_fl != 0 && dlvl < c->min_fl) {
      char dl[16], ml[16];
      fl_str(dlvl, dl, sizeof(dl));
      fl_str(c->min_fl, ml, sizeof(ml));
      snprintf(det, sizeof(det), "dut level %s, format required from %s", dl, ml);
      printf("    NOTE: %s %s not compared: %s\n", c->item, c->name, det);
      fflush(stdout);
      test_skip(c->item, det);
      return;
   }
   if (!dok || !rok) {
      snprintf(det, sizeof(det), "%s CheckFormatSupport hr=0x%08lx (dut) / 0x%08lx (ref)", c->name,
               (unsigned long)(dok ? 0 : dhr), (unsigned long)(rok ? 0 : rhr));
      test_fail(c->item, det);
      return;
   }
   if ((rbits & need) != need) {
      snprintf(det, sizeof(det), "ref %s lacks %s (bits=0x%08x), cannot compare", c->name, rmiss, rbits);
      test_skip(c->item, det);
      return;
   }
   if ((dbits & need) != need) {
      snprintf(det, sizeof(det), "dut %s lacks %s (bits=0x%08x)", c->name, dmiss, dbits);
      test_fail(c->item, det);
      return;
   }

   g_fmt_rt_cur = idx;
   if (!run_both(dut, ref, c->item, work_fmt_blend, &a, &b)) {
      return;
   }
   {
      /* 混合期望值：RGB 按 源α×源 + (1-源α)×目标，alpha 按 SrcBlendAlpha=ONE、DestBlendAlpha=INV_SRC_ALPHA */
      const float sa = g_fmt_ps_color[3];
      float bl[4];
      for (int ch = 0; ch < 3; ch++) {
         bl[ch] = sa * g_fmt_ps_color[ch] + (1.0f - sa) * g_fmt_blend_clear[ch];
      }
      bl[3] = sa + (1.0f - sa) * g_fmt_blend_clear[3];
      if (!fmt_cmp_rows(&a, &b, 2u, 1u, &r)) {
         const size_t texel = r.pos / 2u;
         snprintf(det, sizeof(det), "%s blend texel %zu (x=%zu y=%zu) byte %zu: got 0x%02x want 0x%02x (tol 1)",
                  c->name, texel, texel % FMT_W, texel / FMT_W, r.pos, (unsigned)r.got, (unsigned)r.want);
         test_fail(c->item, det);
         free(a.data);
         free(b.data);
         return;
      }
      if (!fmt_cmp_expect(&a, c->fmt, bl, 1u, &r)) {
         const size_t texel = r.pos / 2u;
         snprintf(det, sizeof(det), "%s blend texel %zu (x=%zu y=%zu) byte %zu: got 0x%02x want 0x%02x (expected)",
                  c->name, texel, texel % FMT_W, texel / FMT_W, r.pos, (unsigned)r.got, (unsigned)r.want);
         test_fail(c->item, det);
         free(a.data);
         free(b.data);
         return;
      }
   }
   free(a.data);
   free(b.data);

   if (!run_both(dut, ref, c->item, work_fmt_msaa, &a, &b)) {
      return;
   }
   if (!fmt_cmp_rows(&a, &b, 2u, 1u, &r)) {
      const size_t texel = r.pos / 2u;
      snprintf(det, sizeof(det), "%s 4x resolve texel %zu (x=%zu y=%zu) byte %zu: got 0x%02x want 0x%02x (tol 1)",
               c->name, texel, texel % FMT_W, texel / FMT_W, r.pos, (unsigned)r.got, (unsigned)r.want);
      test_fail(c->item, det);
      free(a.data);
      free(b.data);
      return;
   }
   if (!fmt_cmp_expect(&a, c->fmt, g_fmt_ps_color, 1u, &r)) {
      const size_t texel = r.pos / 2u;
      snprintf(det, sizeof(det), "%s 4x resolve texel %zu (x=%zu y=%zu) byte %zu: got 0x%02x want 0x%02x (expected)",
               c->name, texel, texel % FMT_W, texel / FMT_W, r.pos, (unsigned)r.got, (unsigned)r.want);
      test_fail(c->item, det);
      free(a.data);
      free(b.data);
      return;
   }
   free(a.data);
   free(b.data);
   test_pass(c->item, "clear + blend draw and 4x MSAA resolve within 1 per byte");
}

static const char *const g_fmt_test_names[5] = { "fmt_bptc", "fmt_16bpp", "fmt_16bpp_rt565", "fmt_16bpp_rt5551",
                                                 "fmt_16bpp_rt4444" };

static void
fmt_skip_all(const char *detail)
{
   for (int i = 0; i < 5; i++) {
      if (probe_only_runs(g_fmt_test_names[i])) {
         test_skip(g_fmt_test_names[i], detail);
      }
   }
}

static void
fmt_release_blobs(void)
{
   ID3DBlob **slots[4] = { &g_fmt_bc_load, &g_fmt_16_load, &g_fmt_vs, &g_fmt_ps };
   for (int i = 0; i < 4; i++) {
      if (*slots[i]) {
         (*slots[i])->lpVtbl->Release(*slots[i]);
         *slots[i] = NULL;
      }
   }
}

/* -fmt 的入口：先编四份字节码，再生成纹理初值、运行五项。编不出时整组 SKIP。 */
static void
t_fmt_all(pdev_t *dut, pdev_t *ref)
{
   if (!probe_only_any(g_fmt_test_names, 5)) {
      return;
   }
   g_step = "fmt shader compile";
   g_fmt_bc_load = compile_hlsl(HLSL_FMT_BC_LOAD, "fmt_bc_load", "cs_5_0");
   g_fmt_16_load = compile_hlsl(HLSL_FMT_16_LOAD, "fmt_16_load", "cs_5_0");
   g_fmt_vs = compile_hlsl(HLSL_FMT_VS, "fmt_vs", "vs_5_0");
   g_fmt_ps = compile_hlsl(HLSL_FMT_PS, "fmt_ps", "ps_5_0");
   if (!g_fmt_bc_load || !g_fmt_16_load || !g_fmt_vs || !g_fmt_ps) {
      printf("NOTE: -fmt subtests are SKIP: no D3DCompile / shader compile failed\n");
      fflush(stdout);
      fmt_skip_all("no D3DCompile / shader compile failed, see line above");
      fmt_release_blobs();
      return;
   }
   fmt_prepare_data();
   if (probe_only_runs("fmt_bptc")) {
      t_fmt_load("fmt_bptc", dut, ref, 0, 4);
   }
   if (probe_only_runs("fmt_16bpp")) {
      t_fmt_load("fmt_16bpp", dut, ref, 4, 3);
   }
   if (probe_only_runs("fmt_16bpp_rt565")) {
      t_fmt_rt(dut, ref, 0);
   }
   if (probe_only_runs("fmt_16bpp_rt5551")) {
      t_fmt_rt(dut, ref, 1);
   }
   if (probe_only_runs("fmt_16bpp_rt4444")) {
      t_fmt_rt(dut, ref, 2);
   }
   fmt_release_blobs();
}

#endif /* FL11PROBE_FL_H */
