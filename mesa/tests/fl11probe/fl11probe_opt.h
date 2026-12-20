/* gpu-win/mesa/tests/fl11probe/fl11probe_opt.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * fl11probe 的 -opt 子测试（文档号 D11-VAL-PFL）。
 * 文档：D11-VAL-PFL
 *   opt_caps     查询 D3D11_OPTIONS1、D3D11_OPTIONS2、D3D11_OPTIONS3、SHADER_CACHE、
 *                MARKER_SUPPORT 与 GPU_VIRTUAL_ADDRESS_SUPPORT，按接口档与功能等级核对字段；
 *   opt_map_buf  带 CPU 访问标志的默认缓冲：Map 写、计算着色器读后写、Map 读；
 *   opt_map_tex  带 CPU 访问标志的 ROW_MAJOR 默认纹理：Map 写、计算着色器采样、Map 读；
 *   opt_sref     像素着色器写 SV_StencilRef，模板操作 REPLACE 与模板测试 EQUAL 两遍绘制；
 *   opt_tuav_set 15 个成组格式的有类型 UAV 读，读到值写进结构化缓冲后读回比对；
 *   opt_tuav_opt 其余 25 个有类型 UAV 写格式逐格式查位表，两边都有有类型读的做同样的比对；
 *   opt_vpidx_one 只设一个视口，顶点着色器与几何着色器写视口号 0 并输出两个普通 varying，像素着色器
 *                按普通 varying 出色；
 *   opt_rtidx_psread 9 层二维数组，几何着色器与顶点着色器写渲染目标数组下标，像素着色器读这个下标并
 *                与普通 varying 一起出色；
 *   opt_vp16     16 个视口与裁剪框各不相同，几何着色器按实例号写视口号，另一个实例写越界的 16；
 *   opt_rtidx_gs 16 层与 256 层的二维数组，几何着色器按实例号写渲染目标数组下标，256 层只画首尾；
 *   opt_rtidx_cube 9 层二维数组与 6 面立方，几何着色器写渲染目标数组下标；
 *   opt_rtidx_ir 单层与 9 层增量渲染压力批，几何着色器按实例号写渲染目标数组下标；
 *   opt_vprt_vs、opt_vprt_ds 顶点、域着色器同时写视口号（15 减实例号）与渲染目标数组下标（实例号）；
 *   opt_clipdist 顶点、几何、域着色器各一遍写两个分量的 SV_ClipDistance（裁掉左边与上边各四分之一）
 *                并输出两个普通 varying，像素着色器只读普通 varying；先一个视口、再 16 个视口；
 *   opt_vp16_ds  16 个视口与裁剪框各不相同，曲面细分绘制，域着色器不写视口号（按规则用 0 号）；
 *   opt_vprt_oor 几何着色器与顶点着色器写越界的视口号与渲染目标数组下标，像素着色器读这两个值；
 *   opt_culldist 顶点、几何着色器各一遍写两个分量的 SV_CullDistance 与一个 SV_ClipDistance，一个图元按剔除距离
 *                整个剔除，另一个有正有负、照画不裁；
 *   opt_clip_psread 顶点着色器写两个寄存器的 SV_ClipDistance，像素着色器读两个寄存器的分量出色；
 *   opt_clip_tess_cp 非零寄存器的 SV_ClipDistance0 经外壳控制点传给域着色器，域插值后写出并裁剪；
 *   opt_clip_psread1 像素着色器保留完整上游接口，但只读取第二个裁剪寄存器 SV_ClipDistance1；
 *   opt_clip_ps_partial 像素着色器的输入签名只含 SV_ClipDistance1（一个在 v3、前面隔一个普通输入，一个被 fxc
 *                排在 v1），按寄存器号读到上游同号寄存器的值；
 *   opt_clip_gs_read 几何着色器读上游的 SV_ClipDistance 出色：输入签名含完整上游接口、只含 SV_ClipDistance1
 *                （在 v3、前面隔一个普通输入）、只含 SV_ClipDistance1（被 fxc 排在 v1）三种，按寄存器号读到
 *                上游同号寄存器的值；
 *   opt_vp_unset 设 4 个视口，几何着色器写视口号 4、8、15 的图元画不出来（没设过的视口各项为 0），在一对
 *                新设备上运行。
 * 本文件由 fl11probe.c 在框架的公共函数之后包含，直接使用框架的判据行、设备创建、编译、
 * 建资源、读回与比对函数。
 *
 * 一项测试使被测设备或参照设备移除后，打一行 "opt_device <dut|ref> removed after <项名>"，
 * 其后各项在同样建法的新设备上运行，各项结果互不掩盖。
 *
 * 接口档只有驱动自己知道，应用侧看不到 DDI 版本。探针按 RK_UMD_DDI 的取值核对；未设时按
 * 能力字段推断下界（MapOnDefaultBuffers 为 1 表示 1.3 以上，MapOnDefaultTextures 等为 1 表示
 * 2.0 以上，着色器缓存非 0 表示 2.2 以上）。按返回值递增取到上界即可。
 */
#ifndef FL11PROBE_OPT_H
#define FL11PROBE_OPT_H

/* D3D11_TEXTURE2D_DESC1 与 ID3D11Device3::CreateTexture2D1 用 d3d11_3.h。
 * fl11probe.c 只含到 d3d11_1.h，这里补上不含 Windows 头之前的部分由它已经包含。 */
#include <d3d11_3.h>

/* 默认缓冲：输入缓冲由 CPU 写、计算着色器读；输出缓冲由计算着色器写、CPU 读。
 * 两个缓冲分开建，避免同一资源同时绑 SRV 与 UAV 时运行时把输入槽解绑。 */
#define OPT_MAP_N 32u
#define OPT_MAP_BYTES (OPT_MAP_N * 4u)
#define OPT_MAP_XOR 0x9E3779B9u

/* 默认纹理：16×16 R8G8B8A8_UNORM，ROW_MAJOR 布局。 */
#define OPT_TEX_W 16u
#define OPT_TEX_H 16u
#define OPT_TEX_BYTES (OPT_TEX_W * OPT_TEX_H * 4u)
#define OPT_TEX_WORDS (OPT_TEX_W * OPT_TEX_H * 4u)

/* 一边的六类能力结构。ok 位为 0 表示该结构的查询失败，值不作判据。 */
typedef struct {
   int ok1, ok2, ok3, ok_sc, ok_mk, ok_gpu;
   D3D11_FEATURE_DATA_D3D11_OPTIONS1 op1;
   D3D11_FEATURE_DATA_D3D11_OPTIONS2 op2;
   D3D11_FEATURE_DATA_D3D11_OPTIONS3 op3;
   D3D11_FEATURE_DATA_SHADER_CACHE sc;
   D3D11_FEATURE_DATA_MARKER_SUPPORT mk;
   D3D11_FEATURE_DATA_GPU_VIRTUAL_ADDRESS_SUPPORT gpu;
} opt_caps_t;

/* 子测试的三种结局：运行完、环境不支持、负载或读回失败。 */
enum {
   OPT_RUN_OK = 1,
   OPT_RUN_UNSUPPORTED = 0,
   OPT_RUN_FAILED = -1,
};

/* 查一类能力结构并在失败时打一行；成功返回 1。 */
static int
opt_query(const char *side, ID3D11Device *dev, const char *what, D3D11_FEATURE feature, void *out, UINT size)
{
   const HRESULT hr = dev->lpVtbl->CheckFeatureSupport(dev, feature, out, size);
   if (FAILED(hr)) {
      printf("    opt_caps %s %s: query failed hr=0x%08lx\n", side, what, (unsigned long)hr);
      fflush(stdout);
      return 0;
   }
   return 1;
}

/* 打印一边的六类结构与 FUNCTION LEVEL。字段按头文件的次序写，便于与驱动日志对账。 */
static void
opt_caps_side(const char *side, ID3D11Device *dev, opt_caps_t *c)
{
   char lv[16];
   memset(c, 0, sizeof(*c));
   fl_str(dev->lpVtbl->GetFeatureLevel(dev), lv, sizeof(lv));
   printf("    opt_caps %s fl=%s\n", side, lv);
   fflush(stdout);

   c->ok1 = opt_query(side, dev, "D3D11_OPTIONS1", D3D11_FEATURE_D3D11_OPTIONS1, &c->op1, (UINT)sizeof(c->op1));
   if (c->ok1) {
      printf("    opt_caps %s D3D11_OPTIONS1 TiledResourcesTier=%d MinMaxFiltering=%d"
             " ClearViewAlsoSupportsDepthOnlyFormats=%d MapOnDefaultBuffers=%d\n",
             side, (int)c->op1.TiledResourcesTier, (int)c->op1.MinMaxFiltering,
             (int)c->op1.ClearViewAlsoSupportsDepthOnlyFormats, (int)c->op1.MapOnDefaultBuffers);
   }

   c->ok2 = opt_query(side, dev, "D3D11_OPTIONS2", D3D11_FEATURE_D3D11_OPTIONS2, &c->op2, (UINT)sizeof(c->op2));
   if (c->ok2) {
      printf("    opt_caps %s D3D11_OPTIONS2 PSSpecifiedStencilRefSupported=%d TypedUAVLoadAdditionalFormats=%d"
             " ROVsSupported=%d ConservativeRasterizationTier=%d\n",
             side, (int)c->op2.PSSpecifiedStencilRefSupported, (int)c->op2.TypedUAVLoadAdditionalFormats,
             (int)c->op2.ROVsSupported, (int)c->op2.ConservativeRasterizationTier);
      printf("    opt_caps %s D3D11_OPTIONS2 TiledResourcesTier=%d MapOnDefaultTextures=%d StandardSwizzle=%d"
             " UnifiedMemoryArchitecture=%d\n",
             side, (int)c->op2.TiledResourcesTier, (int)c->op2.MapOnDefaultTextures, (int)c->op2.StandardSwizzle,
             (int)c->op2.UnifiedMemoryArchitecture);
   }

   c->ok3 = opt_query(side, dev, "D3D11_OPTIONS3", D3D11_FEATURE_D3D11_OPTIONS3, &c->op3, (UINT)sizeof(c->op3));
   if (c->ok3) {
      printf("    opt_caps %s D3D11_OPTIONS3 VPAndRTArrayIndexFromAnyShaderFeedingRasterizer=%d\n", side,
             (int)c->op3.VPAndRTArrayIndexFromAnyShaderFeedingRasterizer);
   }

   c->ok_sc = opt_query(side, dev, "SHADER_CACHE", D3D11_FEATURE_SHADER_CACHE, &c->sc, (UINT)sizeof(c->sc));
   if (c->ok_sc) {
      printf("    opt_caps %s SHADER_CACHE SupportFlags=0x%08x\n", side, (unsigned)c->sc.SupportFlags);
   }

   c->ok_mk = opt_query(side, dev, "MARKER_SUPPORT", D3D11_FEATURE_MARKER_SUPPORT, &c->mk, (UINT)sizeof(c->mk));
   if (c->ok_mk) {
      printf("    opt_caps %s MARKER_SUPPORT Profile=%d\n", side, (int)c->mk.Profile);
   }

   c->ok_gpu = opt_query(side, dev, "GPU_VIRTUAL_ADDRESS_SUPPORT", D3D11_FEATURE_GPU_VIRTUAL_ADDRESS_SUPPORT, &c->gpu,
                         (UINT)sizeof(c->gpu));
   if (c->ok_gpu) {
      printf("    opt_caps %s GPU_VIRTUAL_ADDRESS_SUPPORT MaxGPUVirtualAddressBitsPerResource=%u"
             " MaxGPUVirtualAddressBitsPerProcess=%u\n",
             side, (unsigned)c->gpu.MaxGPUVirtualAddressBitsPerResource,
             (unsigned)c->gpu.MaxGPUVirtualAddressBitsPerProcess);
   }
   fflush(stdout);
}

/* RK_UMD_DDI 的取值映射成四档：111、1.3、2.0（2.1 同档）、2.2（2.6 同档）。
 * 返回 -1 表示未设或取值不在允许集合；后一种情况按不设处理，与驱动一致。 */
static int
opt_ddi_env(int *value, char *raw, size_t rawsz)
{
   char v[32];
   const DWORD n = GetEnvironmentVariableA("RK_UMD_DDI", v, sizeof(v));
   if (n == 0 || n >= sizeof(v)) {
      if (raw && rawsz) {
         raw[0] = '\0';
      }
      return -1;
   }
   if (raw && rawsz) {
      snprintf(raw, rawsz, "%s", v);
   }
   if (!strcmp(v, "111")) {
      *value = 111;
      return 0;
   }
   if (!strcmp(v, "13")) {
      *value = 13;
      return 1;
   }
   if (!strcmp(v, "20")) {
      *value = 20;
      return 2;
   }
   if (!strcmp(v, "21")) {
      *value = 21;
      return 2;
   }
   if (!strcmp(v, "22")) {
      *value = 22;
      return 3;
   }
   if (!strcmp(v, "26")) {
      *value = 26;
      return 3;
   }
   *value = 0;
   return -1;
}

/* 接口档在应用侧的十六进制版本值。 */
static const char *
opt_ddi_hex(int value)
{
   switch (value) {
   case 111: return "0x000b000f";
   case 13: return "0x000b0010";
   case 20: return "0x000b0020";
   case 21: return "0x000b0022";
   case 22: return "0x000b0023";
   case 26: return "0x000b0027";
   default: return "?";
   }
}

/* 未设 RK_UMD_DDI 时按能力字段推断接口档的下界。任何一项可选能力为真都说明运行时问过
 * 对应接口档的 DDI 类型；匹配到哪一档只看这些字段，不看驱动自己报的平铺档。 */
static int
opt_ddi_infer(const opt_caps_t *c)
{
   if (c->ok2 && (c->op2.UnifiedMemoryArchitecture || c->op2.MapOnDefaultTextures ||
                  c->op2.TypedUAVLoadAdditionalFormats || c->op2.PSSpecifiedStencilRefSupported)) {
      return (c->ok_sc && c->sc.SupportFlags != 0) ? 3 : 2;
   }
   if ((c->ok3 && c->op3.VPAndRTArrayIndexFromAnyShaderFeedingRasterizer) ||
       (c->ok2 && c->op2.StandardSwizzle) || (c->ok_sc && c->sc.SupportFlags != 0)) {
      return (c->ok_sc && c->sc.SupportFlags != 0) ? 3 : 2;
   }
   if (c->ok1 && (c->op1.MapOnDefaultBuffers || c->op1.TiledResourcesTier != 0)) {
      return 1;
   }
   return 0;
}

/* 把一处不等写进细节串；ok 置 0。串满了就停，判据行只保留能写下的几处。 */
static void
opt_expect(const char *name, unsigned got, unsigned want, char *det, size_t detsz, int *ok)
{
   if (got == want) {
      return;
   }
   *ok = 0;
   const size_t used = strlen(det);
   if (used < detsz) {
      snprintf(det + used, detsz - used, "%s%s got=%u want=%u", used ? "; " : "", name, got, want);
   }
}

/* 软件屏（-swdll）：被测设备建在 D3D_DRIVER_TYPE_SOFTWARE 的 UMD 上，RESULT 的 adapter= 写成
 * swdll:<DLL>。softpipe 按指令格式读有类型 UAV 时用 PIPE_FORMAT_NONE，读不出值；有类型缓冲
 * UAV 的存储按资源格式落字节，Map(READ) 也看不到计算着色器的写。这两类限制只在电脑的软件屏上
 * 出现，逐位比对因此记 SKIP，上板由 panfrost 判。 */
static int
opt_soft_screen(void)
{
   return g_swdll != NULL || strncmp(g_adapter, "swdll:", 6) == 0;
}

/* opt_caps：两边各查一遍、原样打印。只有本项目设备做字段核对；WARP 只打印。
 * 平铺档由驱动回答，探针看不到原始类型 136 的值，核对它的内部关系（深度清屏与最小最大值
 * 过滤由平铺档推出）而不是钉死 0 或 1。 */
static void
t_opt_caps(pdev_t *dut, pdev_t *ref)
{
   opt_caps_t dc, rc;
   char det[400] = "";
   int ok = 1, value = 0, rank_env = -1, rank;
   char raw[32];
   const D3D_FEATURE_LEVEL lvl = dut->dev->lpVtbl->GetFeatureLevel(dut->dev);

   g_step = "opt_caps queries";
   opt_caps_side("dut", dut->dev, &dc);
   opt_caps_side("ref", ref->dev, &rc);

   if (!dc.ok1 || !dc.ok2 || !dc.ok3 || !dc.ok_sc || !dc.ok_mk || !dc.ok_gpu) {
      const char *what = !dc.ok1   ? "D3D11_OPTIONS1"
                         : !dc.ok2 ? "D3D11_OPTIONS2"
                         : !dc.ok3 ? "D3D11_OPTIONS3"
                         : !dc.ok_sc ? "SHADER_CACHE"
                         : !dc.ok_mk ? "MARKER_SUPPORT"
                                     : "GPU_VIRTUAL_ADDRESS_SUPPORT";
      snprintf(det, sizeof(det), "dut %s query failed", what);
      test_skip("opt_caps", det);
      return;
   }
   if (!rc.ok1 || !rc.ok2 || !rc.ok3 || !rc.ok_sc || !rc.ok_mk || !rc.ok_gpu) {
      printf("    NOTE: opt_caps ref query failed on at least one structure; dut verdict does not use ref\n");
      fflush(stdout);
   }

   rank_env = opt_ddi_env(&value, raw, sizeof(raw));
   if (rank_env >= 0) {
      printf("    opt_caps dut interface=%s (RK_UMD_DDI=%s)\n", opt_ddi_hex(value), raw);
   } else {
      rank = opt_ddi_infer(&dc);
      static const char *const lower[4] = { "0x000b000f", ">=0x000b0010", ">=0x000b0011", ">=0x000b0023" };
      if (raw[0]) {
         printf("    opt_caps dut interface=%s (inferred; RK_UMD_DDI=\"%s\" is not a valid value)\n", lower[rank], raw);
      } else {
         printf("    opt_caps dut interface=%s (inferred; RK_UMD_DDI unset)\n", lower[rank]);
      }
   }
   fflush(stdout);

   if (!g_dut_project) {
      test_pass("opt_caps", "dut is not the project device, printed only");
      return;
   }

   rank = rank_env >= 0 ? rank_env : opt_ddi_infer(&dc);

   /* 平铺档的内部关系：运行时把类型 136 的回答在 OPTIONS1 里夹到 2，再由它推出深度清屏与
    * 最小最大值过滤。OPTIONS2 保留原始档（WARP 报 3、OPTIONS1 报 2），因此比夹过的值。 */
   {
      const unsigned tier2 = (unsigned)dc.op2.TiledResourcesTier;
      const unsigned tier = (unsigned)dc.op1.TiledResourcesTier;
      const unsigned clip = tier2 > 2 ? 2u : tier2;
      if (tier > 2) {
         ok = 0;
         snprintf(det + strlen(det), sizeof(det) - strlen(det), "TiledResourcesTier got=%u want<=2", tier);
      }
      if (tier != clip) {
         if (det[0] && strlen(det) < sizeof(det)) {
            snprintf(det + strlen(det), sizeof(det) - strlen(det), "; ");
         }
         snprintf(det + strlen(det), sizeof(det) - strlen(det),
                  "D3D11_OPTIONS1.TiledResourcesTier got=%u want=min(%u,2)=%u", tier, tier2, clip);
         ok = 0;
      }
      opt_expect("MinMaxFiltering", (unsigned)dc.op1.MinMaxFiltering, tier >= 2 ? 1u : 0u, det, sizeof(det), &ok);
      opt_expect("ClearViewAlsoSupportsDepthOnlyFormats", (unsigned)dc.op1.ClearViewAlsoSupportsDepthOnlyFormats,
                 tier >= 1 ? 1u : 0u, det, sizeof(det), &ok);
   }

   opt_expect("MapOnDefaultBuffers", (unsigned)dc.op1.MapOnDefaultBuffers, rank >= 1 ? 1u : 0u, det, sizeof(det), &ok);
   opt_expect("ROVsSupported", (unsigned)dc.op2.ROVsSupported, 0u, det, sizeof(det), &ok);
   opt_expect("ConservativeRasterizationTier", (unsigned)dc.op2.ConservativeRasterizationTier, 0u, det, sizeof(det),
              &ok);
   opt_expect("StandardSwizzle", (unsigned)dc.op2.StandardSwizzle, 0u, det, sizeof(det), &ok);
   opt_expect("MARKER_SUPPORT.Profile", (unsigned)dc.mk.Profile, 0u, det, sizeof(det), &ok);

   if (rank >= 2) {
      const unsigned fl111 = lvl == D3D_FEATURE_LEVEL_11_1 ? 1u : 0u;
      opt_expect("UnifiedMemoryArchitecture", (unsigned)dc.op2.UnifiedMemoryArchitecture, 1u, det, sizeof(det), &ok);
      opt_expect("MapOnDefaultTextures", (unsigned)dc.op2.MapOnDefaultTextures, 1u, det, sizeof(det), &ok);
      opt_expect("PSSpecifiedStencilRefSupported", (unsigned)dc.op2.PSSpecifiedStencilRefSupported, fl111, det,
                 sizeof(det), &ok);
      opt_expect("TypedUAVLoadAdditionalFormats", (unsigned)dc.op2.TypedUAVLoadAdditionalFormats, 1u, det, sizeof(det),
                 &ok);
      opt_expect("VPAndRTArrayIndexFromAnyShaderFeedingRasterizer",
                 (unsigned)dc.op3.VPAndRTArrayIndexFromAnyShaderFeedingRasterizer, fl111, det, sizeof(det), &ok);
   } else {
      opt_expect("UnifiedMemoryArchitecture", (unsigned)dc.op2.UnifiedMemoryArchitecture, 0u, det, sizeof(det), &ok);
      opt_expect("MapOnDefaultTextures", (unsigned)dc.op2.MapOnDefaultTextures, 0u, det, sizeof(det), &ok);
      opt_expect("PSSpecifiedStencilRefSupported", (unsigned)dc.op2.PSSpecifiedStencilRefSupported, 0u, det,
                 sizeof(det), &ok);
      opt_expect("TypedUAVLoadAdditionalFormats", (unsigned)dc.op2.TypedUAVLoadAdditionalFormats, 0u, det, sizeof(det),
                 &ok);
      opt_expect("VPAndRTArrayIndexFromAnyShaderFeedingRasterizer",
                 (unsigned)dc.op3.VPAndRTArrayIndexFromAnyShaderFeedingRasterizer, 0u, det, sizeof(det), &ok);
   }
   /* 每资源位数：2.0 起运行时按类型 153 的 D3DWDDM2_0DDI_GPUVA_CAPS_DATA 回答
    * （询问之后取小再存字段），驱动回 40；
    * 1.1 与 1.3 运行时不询问这一类型（询问要求接口序号不小于 7），用
    * 默认的 38（运行时内置的缺省值 0x26/0x26）。 */
   const unsigned gpu_va_bits = rank >= 2 ? 40u : 38u;
   /* 每进程位数不是由驱动的每资源位数加位得来：运行时另取
    * KMTQAITYPE_QUERY_GPUMMU_CAPS（34）的 D3DKMT_GPUMMU_CAPS.VirtualAddressBitCount
    * （按物理适配器取小后存字段）。开发板实测为 48；
    * 电脑的 WARP 实测每资源 32、每进程 47，可见两值各自独立。1.1 与 1.3 同用 38。 */
   const unsigned gpu_va_process_bits = rank >= 2 ? 48u : 38u;
   opt_expect("MaxGPUVirtualAddressBitsPerResource", (unsigned)dc.gpu.MaxGPUVirtualAddressBitsPerResource,
              gpu_va_bits, det, sizeof(det), &ok);
   opt_expect("MaxGPUVirtualAddressBitsPerProcess", (unsigned)dc.gpu.MaxGPUVirtualAddressBitsPerProcess,
              gpu_va_process_bits, det, sizeof(det), &ok);
   /* 2.2 起运行时询问类型 155（接口序号大于 9 或序号为 9 且构建号
    * 不小于 2），回答非 0 时置运行时缓存；应用看到的 SupportFlags 是
    * AUTOMATIC_INPROC_CACHE（0x1）与 AUTOMATIC_DISK_CACHE（0x2）两位，共 3。
    * 2.1 及以下不询问，驱动也不请求缓存，SupportFlags 为 0。 */
   opt_expect("SHADER_CACHE.SupportFlags", (unsigned)dc.sc.SupportFlags, rank >= 3 ? 3u : 0u, det, sizeof(det), &ok);

   if (ok) {
      test_pass("opt_caps", "project device fields match the runtime criteria");
   } else {
      test_fail("opt_caps", det);
   }
}

/* ---- opt_map_buf ------------------------------------------------------------------------------------ */

/* 一边的默认缓冲结果：data 是 Map 读回的整块字节，unsupported 表示 MapOnDefaultBuffers 为 0，
 * stage 写明失败发生在哪一步。 */
typedef struct {
   int unsupported;
   HRESULT hr;
   const char *stage;
   uint32_t *data;
   SIZE_T bytes;
} opt_buf_res;

/* 前 OPT_MAP_N 个元素的初值。两侧与 CPU 期望值用同一算式，避免两边同错。 */
static uint32_t
opt_map_src(unsigned i)
{
   return 0x01010101u * (i + 1u) + 0xDEADBEEFu;
}

static int
opt_map_buf_side(pdev_t *d, ID3DBlob *blob, opt_buf_res *r)
{
   D3D11_FEATURE_DATA_D3D11_OPTIONS1 o1;
   D3D11_BUFFER_DESC bd;
   D3D11_SHADER_RESOURCE_VIEW_DESC sd;
   D3D11_UNORDERED_ACCESS_VIEW_DESC ud;
   ID3D11Buffer *in = NULL, *out = NULL;
   ID3D11ShaderResourceView *srv = NULL;
   ID3D11UnorderedAccessView *uav = NULL;
   ID3D11ComputeShader *cs = NULL;
   D3D11_MAPPED_SUBRESOURCE m;
   uint32_t init[OPT_MAP_N];
   memset(r, 0, sizeof(*r));
   r->stage = "OPTIONS1 query";
   r->hr = d->dev->lpVtbl->CheckFeatureSupport(d->dev, D3D11_FEATURE_D3D11_OPTIONS1, &o1, (UINT)sizeof(o1));
   if (FAILED(r->hr)) {
      return OPT_RUN_FAILED;
   }
   if (!o1.MapOnDefaultBuffers) {
      r->unsupported = 1;
      r->stage = "MapOnDefaultBuffers=0";
      return OPT_RUN_UNSUPPORTED;
   }

   for (unsigned i = 0; i < OPT_MAP_N; i++) {
      init[i] = opt_map_src(i);
   }

   r->stage = "CreateBuffer(input)";
   memset(&bd, 0, sizeof(bd));
   bd.ByteWidth = OPT_MAP_BYTES;
   bd.Usage = D3D11_USAGE_DEFAULT;
   bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
   bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
   r->hr = d->dev->lpVtbl->CreateBuffer(d->dev, &bd, NULL, &in);
   if (FAILED(r->hr) || !in) {
      goto fail;
   }

   r->stage = "Map(WRITE) input";
   r->hr = d->ctx->lpVtbl->Map(d->ctx, (ID3D11Resource *)in, 0, D3D11_MAP_WRITE, 0, &m);
   if (FAILED(r->hr)) {
      goto fail;
   }
   memcpy(m.pData, init, OPT_MAP_BYTES);
   d->ctx->lpVtbl->Unmap(d->ctx, (ID3D11Resource *)in, 0);

   r->stage = "CreateBuffer(output)";
   memset(&bd, 0, sizeof(bd));
   bd.ByteWidth = OPT_MAP_BYTES;
   bd.Usage = D3D11_USAGE_DEFAULT;
   bd.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
   bd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
   r->hr = d->dev->lpVtbl->CreateBuffer(d->dev, &bd, NULL, &out);
   if (FAILED(r->hr) || !out) {
      goto fail;
   }

   r->stage = "CreateShaderResourceView";
   memset(&sd, 0, sizeof(sd));
   sd.Format = DXGI_FORMAT_R32_UINT;
   sd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
   sd.Buffer.FirstElement = 0;
   sd.Buffer.NumElements = OPT_MAP_N;
   r->hr = d->dev->lpVtbl->CreateShaderResourceView(d->dev, (ID3D11Resource *)in, &sd, &srv);
   if (FAILED(r->hr) || !srv) {
      goto fail;
   }

   r->stage = "CreateUnorderedAccessView";
   memset(&ud, 0, sizeof(ud));
   ud.Format = DXGI_FORMAT_R32_UINT;
   ud.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
   ud.Buffer.FirstElement = 0;
   ud.Buffer.NumElements = OPT_MAP_N;
   r->hr = d->dev->lpVtbl->CreateUnorderedAccessView(d->dev, (ID3D11Resource *)out, &ud, &uav);
   if (FAILED(r->hr) || !uav) {
      goto fail;
   }

   r->stage = "CreateComputeShader";
   r->hr = d->dev->lpVtbl->CreateComputeShader(d->dev, blob->lpVtbl->GetBufferPointer(blob),
                                               blob->lpVtbl->GetBufferSize(blob), NULL, &cs);
   if (FAILED(r->hr) || !cs) {
      goto fail;
   }

   r->stage = "Dispatch";
   d->ctx->lpVtbl->CSSetShaderResources(d->ctx, 0, 1, &srv);
   d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, 1, &uav, NULL);
   d->ctx->lpVtbl->CSSetShader(d->ctx, cs, NULL, 0);
   d->ctx->lpVtbl->Dispatch(d->ctx, 1, 1, 1);
   cs_unbind_all(d);

   r->stage = "Map(READ) output";
   r->data = malloc(OPT_MAP_BYTES);
   if (!r->data) {
      r->stage = "malloc";
      r->hr = E_OUTOFMEMORY;
      goto fail;
   }
   r->hr = d->ctx->lpVtbl->Map(d->ctx, (ID3D11Resource *)out, 0, D3D11_MAP_READ, 0, &m);
   if (FAILED(r->hr)) {
      goto fail;
   }
   memcpy(r->data, m.pData, OPT_MAP_BYTES);
   d->ctx->lpVtbl->Unmap(d->ctx, (ID3D11Resource *)out, 0);
   r->bytes = OPT_MAP_BYTES;

   if (cs) {
      cs->lpVtbl->Release(cs);
   }
   if (uav) {
      uav->lpVtbl->Release(uav);
   }
   if (srv) {
      srv->lpVtbl->Release(srv);
   }
   if (out) {
      out->lpVtbl->Release(out);
   }
   if (in) {
      in->lpVtbl->Release(in);
   }
   return OPT_RUN_OK;

fail:
   if (cs) {
      cs->lpVtbl->Release(cs);
   }
   if (uav) {
      uav->lpVtbl->Release(uav);
   }
   if (srv) {
      srv->lpVtbl->Release(srv);
   }
   if (out) {
      out->lpVtbl->Release(out);
   }
   if (in) {
      in->lpVtbl->Release(in);
   }
   free(r->data);
   r->data = NULL;
   r->bytes = 0;
   return OPT_RUN_FAILED;
}

/* 带 MISC_BUFFER_ALLOW_RAW_VIEWS 的可映射默认缓冲：建 UAV 绑定位、CPU 读写，只做
 * Map 写、Map 读。运行库对这一位放行（D3D11.3 功能规格 5.6.1.3），驱动建的是普通
 * 默认缓冲；Edge 的 D3D11 后端建缓冲时就带这一位。 */
static int
opt_map_buf_misc_side(pdev_t *d, opt_buf_res *r)
{
   D3D11_FEATURE_DATA_D3D11_OPTIONS1 o1;
   D3D11_BUFFER_DESC bd;
   D3D11_MAPPED_SUBRESOURCE m;
   ID3D11Buffer *buf = NULL;
   uint32_t init[OPT_MAP_N];
   memset(r, 0, sizeof(*r));
   r->stage = "OPTIONS1 query";
   r->hr = d->dev->lpVtbl->CheckFeatureSupport(d->dev, D3D11_FEATURE_D3D11_OPTIONS1, &o1, (UINT)sizeof(o1));
   if (FAILED(r->hr)) {
      return OPT_RUN_FAILED;
   }
   if (!o1.MapOnDefaultBuffers) {
      r->unsupported = 1;
      r->stage = "MapOnDefaultBuffers=0";
      return OPT_RUN_UNSUPPORTED;
   }

   for (unsigned i = 0; i < OPT_MAP_N; i++) {
      init[i] = opt_map_src(i);
   }

   r->stage = "CreateBuffer(ALLOW_RAW_VIEWS)";
   memset(&bd, 0, sizeof(bd));
   bd.ByteWidth = OPT_MAP_BYTES;
   bd.Usage = D3D11_USAGE_DEFAULT;
   bd.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
   bd.CPUAccessFlags = D3D11_CPU_ACCESS_READ | D3D11_CPU_ACCESS_WRITE;
   bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
   r->hr = d->dev->lpVtbl->CreateBuffer(d->dev, &bd, NULL, &buf);
   if (FAILED(r->hr) || !buf) {
      goto fail;
   }

   r->stage = "Map(WRITE) ALLOW_RAW_VIEWS";
   r->hr = d->ctx->lpVtbl->Map(d->ctx, (ID3D11Resource *)buf, 0, D3D11_MAP_WRITE, 0, &m);
   if (FAILED(r->hr)) {
      goto fail;
   }
   memcpy(m.pData, init, OPT_MAP_BYTES);
   d->ctx->lpVtbl->Unmap(d->ctx, (ID3D11Resource *)buf, 0);

   r->stage = "Map(READ) ALLOW_RAW_VIEWS";
   r->data = malloc(OPT_MAP_BYTES);
   if (!r->data) {
      r->stage = "malloc";
      r->hr = E_OUTOFMEMORY;
      goto fail;
   }
   r->hr = d->ctx->lpVtbl->Map(d->ctx, (ID3D11Resource *)buf, 0, D3D11_MAP_READ, 0, &m);
   if (FAILED(r->hr)) {
      goto fail;
   }
   memcpy(r->data, m.pData, OPT_MAP_BYTES);
   d->ctx->lpVtbl->Unmap(d->ctx, (ID3D11Resource *)buf, 0);
   r->bytes = OPT_MAP_BYTES;

   buf->lpVtbl->Release(buf);
   return OPT_RUN_OK;

fail:
   if (buf) {
      buf->lpVtbl->Release(buf);
   }
   free(r->data);
   r->data = NULL;
   r->bytes = 0;
   return OPT_RUN_FAILED;
}

static void
t_opt_map_buf(pdev_t *dut, pdev_t *ref)
{
   ID3DBlob *blob = NULL;
   opt_buf_res a, b, c = { 0 }, e = { 0 };
   cmp_t r;
   char det[240] = "";
   int ok = 1;

   /* 软件屏的 Map(READ) 看不到计算着色器的 UAV 写（写已落到资源上，加栅栏也不变），这是
    * docs/d3d11/optional/uma-map-default/testing.md 记的既有软件屏限制；逐位比对记 SKIP，
    * 上板由 panfrost 判。 */
   if (opt_soft_screen()) {
      test_skip("opt_map_buf", "software screen Map(READ) does not see compute UAV writes; judged on panfrost");
      return;
   }

   g_step = "opt_map_buf compile";
   blob = compile_hlsl("Buffer<uint> g_in : register(t0);\n"
                       "RWBuffer<uint> g_out : register(u0);\n"
                       "[numthreads(32,1,1)]\n"
                       "void opt_map_buf(uint3 dtid : SV_DispatchThreadID) {\n"
                       "  g_out[dtid.x] = g_in[dtid.x] ^ 0x9E3779B9u;\n"
                       "}\n",
                       "opt_map_buf", "cs_5_0");
   if (!blob) {
      test_skip("opt_map_buf", "no D3DCompile / compile failed, see line above");
      return;
   }

   g_step = "opt_map_buf dut";
   const int ds = opt_map_buf_side(dut, blob, &a);
   g_step = "opt_map_buf ref";
   const int rs = opt_map_buf_side(ref, blob, &b);
   blob->lpVtbl->Release(blob);

   if (ds == OPT_RUN_FAILED) {
      snprintf(det, sizeof(det), "dut %s failed hr=0x%08lx", a.stage, (unsigned long)a.hr);
      test_fail("opt_map_buf", det);
      goto done;
   }
   if (ds == OPT_RUN_UNSUPPORTED) {
      snprintf(det, sizeof(det), "dut %s", a.stage);
      test_skip("opt_map_buf", det);
      goto done;
   }

   /* 对 CPU 期望值比一遍：两边同错（例如 Map 的写入没有到 GPU）时 dut vs ref 抓不住。 */
   {
      static uint32_t exp[OPT_MAP_N];
      for (unsigned i = 0; i < OPT_MAP_N; i++) {
         exp[i] = opt_map_src(i) ^ OPT_MAP_XOR;
      }
      cmp_bytes(a.data, exp, OPT_MAP_BYTES, &r);
      if (!r.ok) {
         snprintf(det, sizeof(det), "dut vs expected word %zu: got 0x%08x want 0x%08x", r.pos / 4u, r.got, r.want);
         ok = 0;
      }
   }
   if (ok && rs == OPT_RUN_OK) {
      cmp_bytes(a.data, b.data, OPT_MAP_BYTES, &r);
      if (!r.ok) {
         snprintf(det, sizeof(det), "dut vs ref word %zu: got 0x%08x want 0x%08x", r.pos / 4u, r.got, r.want);
         ok = 0;
      }
   }

   /* 带 MISC_BUFFER_ALLOW_RAW_VIEWS 的默认缓冲：Map 写、Map 读，读回等于写入的值。 */
   g_step = "opt_map_buf ALLOW_RAW_VIEWS dut";
   const int ms = opt_map_buf_misc_side(dut, &c);
   g_step = "opt_map_buf ALLOW_RAW_VIEWS ref";
   const int mrs = opt_map_buf_misc_side(ref, &e);
   if (ms == OPT_RUN_FAILED) {
      if (ok) {
         snprintf(det, sizeof(det), "ALLOW_RAW_VIEWS %s failed hr=0x%08lx", c.stage, (unsigned long)c.hr);
      }
      ok = 0;
   } else if (ms == OPT_RUN_OK) {
      static uint32_t mexp[OPT_MAP_N];
      for (unsigned i = 0; i < OPT_MAP_N; i++) {
         mexp[i] = opt_map_src(i);
      }
      cmp_bytes(c.data, mexp, OPT_MAP_BYTES, &r);
      if (!r.ok) {
         if (ok) {
            snprintf(det, sizeof(det), "ALLOW_RAW_VIEWS dut vs expected word %zu: got 0x%08x want 0x%08x",
                     r.pos / 4u, r.got, r.want);
         }
         ok = 0;
      } else if (mrs == OPT_RUN_OK) {
         cmp_bytes(c.data, e.data, OPT_MAP_BYTES, &r);
         if (!r.ok) {
            if (ok) {
               snprintf(det, sizeof(det), "ALLOW_RAW_VIEWS dut vs ref word %zu: got 0x%08x want 0x%08x",
                        r.pos / 4u, r.got, r.want);
            }
            ok = 0;
         }
      }
      if (mrs == OPT_RUN_FAILED) {
         printf("    NOTE: opt_map_buf ALLOW_RAW_VIEWS ref not run: %s\n", e.stage);
         fflush(stdout);
      }
   } else {
      printf("    NOTE: opt_map_buf ALLOW_RAW_VIEWS dut %s\n", c.stage);
      fflush(stdout);
   }

   if (ok) {
      if (rs == OPT_RUN_OK) {
         test_pass("opt_map_buf", "default buffer map write -> CS read/write -> map read; "
                   "ALLOW_RAW_VIEWS buffer map write/read, 128 bytes identical");
      } else {
         snprintf(det, sizeof(det), "dut only; ref %s", b.stage);
         printf("    NOTE: opt_map_buf ref not run: %s\n", b.stage);
         fflush(stdout);
         test_pass("opt_map_buf", det);
      }
   } else {
      test_fail("opt_map_buf", det);
   }
done:
   free(a.data);
   free(b.data);
   free(c.data);
   free(e.data);
}

/* ---- opt_map_tex ------------------------------------------------------------------------------------ */

typedef struct {
   int unsupported;
   HRESULT hr;
   const char *stage;
   uint8_t *tex; /* Map 读回的纹理，按行距压实成 16×16×4 */
   uint32_t *samples; /* 计算着色器采样结果，256 个 uint4 */
} opt_tex_res;

/* CPU 期望图：每个纹素的 RGBA。点采样按像素中心取值，换算回 8 位码后应与这张图逐字节相同。 */
static void
opt_tex_expect(uint8_t *out)
{
   for (unsigned y = 0; y < OPT_TEX_H; y++) {
      for (unsigned x = 0; x < OPT_TEX_W; x++) {
         const size_t o = ((size_t)y * OPT_TEX_W + x) * 4u;
         out[o + 0] = (uint8_t)((13u * x + 7u * y + 5u) & 0xFFu);
         out[o + 1] = (uint8_t)((0xA5u ^ (0x10u * x)) & 0xFFu);
         out[o + 2] = (uint8_t)((37u * y + 5u * x) & 0xFFu);
         out[o + 3] = 0xFFu;
      }
   }
}

static int
opt_map_tex_side(pdev_t *d, ID3DBlob *blob, opt_tex_res *r)
{
   D3D11_FEATURE_DATA_D3D11_OPTIONS2 o2;
   D3D11_TEXTURE2D_DESC1 td;
   D3D11_TEXTURE2D_DESC tdc;
   D3D11_SHADER_RESOURCE_VIEW_DESC sd;
   D3D11_BUFFER_DESC bd;
   D3D11_SAMPLER_DESC smd;
   ID3D11Device3 *dev3 = NULL;
   ID3D11Texture2D1 *tex1 = NULL;
   ID3D11Texture2D *tex = NULL;
   ID3D11Texture2D *copytex = NULL;
   ID3D11ShaderResourceView *srv = NULL;
   ID3D11Buffer *outb = NULL;
   ID3D11UnorderedAccessView *uav = NULL;
   ID3D11ComputeShader *cs = NULL;
   ID3D11SamplerState *samp = NULL;
   D3D11_MAPPED_SUBRESOURCE m;
   uint8_t pattern[OPT_TEX_BYTES];
   rb_t rb;
   memset(r, 0, sizeof(*r));
   memset(&rb, 0, sizeof(rb));
   opt_tex_expect(pattern);

   r->stage = "OPTIONS2 query";
   r->hr = d->dev->lpVtbl->CheckFeatureSupport(d->dev, D3D11_FEATURE_D3D11_OPTIONS2, &o2, (UINT)sizeof(o2));
   if (FAILED(r->hr)) {
      return OPT_RUN_FAILED;
   }
   if (!o2.MapOnDefaultTextures) {
      r->unsupported = 1;
      r->stage = "MapOnDefaultTextures=0";
      return OPT_RUN_UNSUPPORTED;
   }

   r->stage = "QueryInterface ID3D11Device3";
   r->hr = d->dev->lpVtbl->QueryInterface(d->dev, &IID_ID3D11Device3, (void **)&dev3);
   if (FAILED(r->hr) || !dev3) {
      return OPT_RUN_FAILED;
   }

   r->stage = "CreateTexture2D1";
   memset(&td, 0, sizeof(td));
   td.Width = OPT_TEX_W;
   td.Height = OPT_TEX_H;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = 0;
   td.CPUAccessFlags = D3D11_CPU_ACCESS_READ | D3D11_CPU_ACCESS_WRITE;
   td.TextureLayout = D3D11_TEXTURE_LAYOUT_ROW_MAJOR;
   r->hr = dev3->lpVtbl->CreateTexture2D1(dev3, &td, NULL, &tex1);
   if (FAILED(r->hr) || !tex1) {
      goto fail;
   }
   tex = (ID3D11Texture2D *)tex1;

   r->stage = "Map(WRITE)";
   r->hr = d->ctx->lpVtbl->Map(d->ctx, (ID3D11Resource *)tex, 0, D3D11_MAP_WRITE, 0, &m);
   if (FAILED(r->hr)) {
      goto fail;
   }
   if (m.RowPitch < (SIZE_T)OPT_TEX_W * 4u) {
      r->stage = "Map(WRITE) RowPitch";
      r->hr = E_INVALIDARG;
      d->ctx->lpVtbl->Unmap(d->ctx, (ID3D11Resource *)tex, 0);
      goto fail;
   }
   for (unsigned y = 0; y < OPT_TEX_H; y++) {
      memcpy((uint8_t *)m.pData + (SIZE_T)y * m.RowPitch, pattern + (SIZE_T)y * OPT_TEX_W * 4u, (SIZE_T)OPT_TEX_W * 4u);
   }
   d->ctx->lpVtbl->Unmap(d->ctx, (ID3D11Resource *)tex, 0);

   /* 运行时在这里不允许默认纹理同时带 CPU 访问标志与绑定标志（电脑实测 bind 非 0 一律 E_INVALIDARG），
    * 因此采样经一份不带 CPU 访问的副本：先 Map 写，再 CopyResource 到副本，最后才 Map 读原纹理。 */
   r->stage = "CreateTexture2D(sample copy)";
   memset(&tdc, 0, sizeof(tdc));
   tdc.Width = OPT_TEX_W;
   tdc.Height = OPT_TEX_H;
   tdc.MipLevels = 1;
   tdc.ArraySize = 1;
   tdc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
   tdc.SampleDesc.Count = 1;
   tdc.Usage = D3D11_USAGE_DEFAULT;
   tdc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
   r->hr = d->dev->lpVtbl->CreateTexture2D(d->dev, &tdc, NULL, &copytex);
   if (FAILED(r->hr) || !copytex) {
      goto fail;
   }
   r->stage = "CopyResource(sample copy)";
   d->ctx->lpVtbl->CopyResource(d->ctx, (ID3D11Resource *)copytex, (ID3D11Resource *)tex);

   r->stage = "CreateShaderResourceView";
   memset(&sd, 0, sizeof(sd));
   sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
   sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
   sd.Texture2D.MipLevels = 1;
   r->hr = d->dev->lpVtbl->CreateShaderResourceView(d->dev, (ID3D11Resource *)copytex, &sd, &srv);
   if (FAILED(r->hr) || !srv) {
      goto fail;
   }

   r->stage = "CreateBuffer";
   memset(&bd, 0, sizeof(bd));
   bd.ByteWidth = OPT_TEX_W * OPT_TEX_H * 16u;
   bd.Usage = D3D11_USAGE_DEFAULT;
   bd.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
   bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
   bd.StructureByteStride = 16;
   r->hr = d->dev->lpVtbl->CreateBuffer(d->dev, &bd, NULL, &outb);
   if (FAILED(r->hr) || !outb) {
      goto fail;
   }
   uav = mk_uav_struct(d, outb, OPT_TEX_W * OPT_TEX_H, &r->hr);
   if (!uav) {
      r->stage = "CreateUnorderedAccessView";
      goto fail;
   }

   r->stage = "CreateComputeShader";
   r->hr = d->dev->lpVtbl->CreateComputeShader(d->dev, blob->lpVtbl->GetBufferPointer(blob),
                                               blob->lpVtbl->GetBufferSize(blob), NULL, &cs);
   if (FAILED(r->hr) || !cs) {
      goto fail;
   }

   r->stage = "CreateSamplerState";
   memset(&smd, 0, sizeof(smd));
   smd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
   smd.AddressU = smd.AddressV = smd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
   smd.MaxAnisotropy = 1;
   smd.ComparisonFunc = D3D11_COMPARISON_NEVER;
   smd.MaxLOD = D3D11_FLOAT32_MAX;
   r->hr = d->dev->lpVtbl->CreateSamplerState(d->dev, &smd, &samp);
   if (FAILED(r->hr) || !samp) {
      goto fail;
   }

   r->stage = "Dispatch";
   d->ctx->lpVtbl->CSSetShaderResources(d->ctx, 0, 1, &srv);
   d->ctx->lpVtbl->CSSetSamplers(d->ctx, 0, 1, &samp);
   d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, 1, &uav, NULL);
   d->ctx->lpVtbl->CSSetShader(d->ctx, cs, NULL, 0);
   d->ctx->lpVtbl->Dispatch(d->ctx, OPT_TEX_W / 16u, OPT_TEX_H / 16u, 1);
   cs_unbind_all(d);

   r->stage = "readback sample buffer";
   if (!readback_buffer(d->dev, d->ctx, outb, &rb, &r->hr)) {
      goto fail;
   }
   r->samples = (uint32_t *)rb.data;
   rb.data = NULL;

   r->stage = "Map(READ)";
   r->hr = d->ctx->lpVtbl->Map(d->ctx, (ID3D11Resource *)tex, 0, D3D11_MAP_READ, 0, &m);
   if (FAILED(r->hr)) {
      goto fail;
   }
   if (m.RowPitch < (SIZE_T)OPT_TEX_W * 4u) {
      r->stage = "Map(READ) RowPitch";
      r->hr = E_INVALIDARG;
      d->ctx->lpVtbl->Unmap(d->ctx, (ID3D11Resource *)tex, 0);
      goto fail;
   }
   r->tex = malloc(OPT_TEX_BYTES);
   if (r->tex) {
      for (unsigned y = 0; y < OPT_TEX_H; y++) {
         memcpy(r->tex + (SIZE_T)y * OPT_TEX_W * 4u, (uint8_t *)m.pData + (SIZE_T)y * m.RowPitch,
                (SIZE_T)OPT_TEX_W * 4u);
      }
   }
   d->ctx->lpVtbl->Unmap(d->ctx, (ID3D11Resource *)tex, 0);
   if (!r->tex) {
      r->stage = "malloc";
      r->hr = E_OUTOFMEMORY;
      goto fail;
   }

   if (samp) {
      samp->lpVtbl->Release(samp);
   }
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
   if (copytex) {
      copytex->lpVtbl->Release(copytex);
   }
   if (tex) {
      tex->lpVtbl->Release(tex);
   }
   if (dev3) {
      dev3->lpVtbl->Release(dev3);
   }
   return OPT_RUN_OK;

fail:
   if (samp) {
      samp->lpVtbl->Release(samp);
   }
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
   if (copytex) {
      copytex->lpVtbl->Release(copytex);
   }
   if (tex) {
      tex->lpVtbl->Release(tex);
   }
   if (dev3) {
      dev3->lpVtbl->Release(dev3);
   }
   free(rb.data);
   free(r->samples);
   r->samples = NULL;
   free(r->tex);
   r->tex = NULL;
   return OPT_RUN_FAILED;
}

static void
t_opt_map_tex(pdev_t *dut, pdev_t *ref)
{
   ID3DBlob *blob = NULL;
   opt_tex_res a, b;
   cmp_t r;
   char det[240] = "";
   int ok = 1;
   uint8_t exp[OPT_TEX_BYTES];

   g_step = "opt_map_tex compile";
   blob = compile_hlsl("Texture2D<float4> g_tex : register(t0);\n"
                       "SamplerState g_smp : register(s0);\n"
                       "RWStructuredBuffer<uint4> g_out : register(u0);\n"
                       "[numthreads(16,16,1)]\n"
                       "void opt_map_tex(uint3 dtid : SV_DispatchThreadID) {\n"
                       "  float2 uv = (float2(dtid.xy) + 0.5) / 16.0;\n"
                       "  float4 c = g_tex.SampleLevel(g_smp, uv, 0);\n"
                       "  g_out[dtid.y * 16u + dtid.x] = uint4((uint)(c.x * 255.0 + 0.5), (uint)(c.y * 255.0 + 0.5),\n"
                       "                                       (uint)(c.z * 255.0 + 0.5), (uint)(c.w * 255.0 + 0.5));\n"
                       "}\n",
                       "opt_map_tex", "cs_5_0");
   if (!blob) {
      test_skip("opt_map_tex", "no D3DCompile / compile failed, see line above");
      return;
   }

   g_step = "opt_map_tex dut";
   const int ds = opt_map_tex_side(dut, blob, &a);
   g_step = "opt_map_tex ref";
   const int rs = opt_map_tex_side(ref, blob, &b);
   blob->lpVtbl->Release(blob);

   if (ds == OPT_RUN_FAILED) {
      snprintf(det, sizeof(det), "dut %s failed hr=0x%08lx", a.stage, (unsigned long)a.hr);
      test_fail("opt_map_tex", det);
      goto done;
   }
   if (ds == OPT_RUN_UNSUPPORTED) {
      snprintf(det, sizeof(det), "dut %s", a.stage);
      test_skip("opt_map_tex", det);
      goto done;
   }

   opt_tex_expect(exp);
   cmp_tex_rows(a.tex, OPT_TEX_W * 4u, exp, OPT_TEX_W * 4u, OPT_TEX_W, OPT_TEX_H, 0, &r);
   if (!r.ok) {
      snprintf(det, sizeof(det), "dut map read vs expected byte %zu: got 0x%02x want 0x%02x", r.pos, r.got, r.want);
      ok = 0;
   }
   if (ok) {
      static uint32_t sexp[OPT_TEX_WORDS];
      for (unsigned i = 0; i < OPT_TEX_W * OPT_TEX_H; i++) {
         for (unsigned k = 0; k < 4u; k++) {
            sexp[i * 4u + k] = exp[i * 4u + k];
         }
      }
      cmp_bytes(a.samples, sexp, OPT_TEX_WORDS * 4u, &r);
      if (!r.ok) {
         snprintf(det, sizeof(det), "dut sample vs expected word %zu: got %u want %u", r.pos / 4u, r.got, r.want);
         ok = 0;
      }
   }
   if (ok && rs == OPT_RUN_OK) {
      cmp_tex_rows(a.tex, OPT_TEX_W * 4u, b.tex, OPT_TEX_W * 4u, OPT_TEX_W, OPT_TEX_H, 0, &r);
      if (!r.ok) {
         snprintf(det, sizeof(det), "dut vs ref map read byte %zu: got 0x%02x want 0x%02x", r.pos, r.got, r.want);
         ok = 0;
      }
      if (ok) {
         cmp_bytes(a.samples, b.samples, OPT_TEX_WORDS * 4u, &r);
         if (!r.ok) {
            snprintf(det, sizeof(det), "dut vs ref sample byte %zu: got 0x%08x want 0x%08x", r.pos / 4u, r.got, r.want);
            ok = 0;
         }
      }
   }
   if (ok) {
      if (rs == OPT_RUN_OK) {
         test_pass("opt_map_tex", "ROW_MAJOR default texture map write -> sample -> map read, 1024 bytes identical");
      } else {
         snprintf(det, sizeof(det), "dut only; ref %s", b.stage);
         printf("    NOTE: opt_map_tex ref not run: %s\n", b.stage);
         fflush(stdout);
         test_pass("opt_map_tex", det);
      }
   } else {
      test_fail("opt_map_tex", det);
   }
done:
   free(a.tex);
   free(a.samples);
   free(b.tex);
   free(b.samples);
}

/* ---- opt_sref --------------------------------------------------------------------------------------- */

/* 模板参考值：像素着色器写 SV_StencilRef。第一遍打开模板操作 REPLACE，把着色器写的参考值写进模板
 * 缓冲，只画左半幅；第二遍按模板测试（EQUAL 参考值）画全屏三角。左半幅的模板等于参考值，第二遍覆盖
 * 成颜色 B；右半幅的模板停在清屏值 0，第二遍的片元被丢弃，颜色停在清屏黑。这样"没写模板"（左半幅
 * 仍是第一遍的颜色）与"测试恒通过"（右半幅也变成颜色 B）都能被期望图抓住。 */
#define OPT_SREF_W 64u
#define OPT_SREF_H 64u
#define OPT_SREF_BYTES (OPT_SREF_W * OPT_SREF_H * 4u)
#define OPT_SREF_REF 90u
#define OPT_SREF_B_R 0xBFu /* 第二遍颜色 0.75/0.25/0.5/1 */
#define OPT_SREF_B_G 0x40u
#define OPT_SREF_B_B 0x80u

typedef struct {
   HRESULT hr;
   const char *stage;
   uint8_t *color; /* Map 读回的渲染目标，按行距压实成 64×64×4 */
} opt_sref_res;

static ID3DBlob *g_opt_sref_vs_half, *g_opt_sref_vs_full, *g_opt_sref_ps_ref, *g_opt_sref_ps_b;

/* 左半幅两个三角形：x 从 -1 到 0，y 覆盖整个视口。像素中心没有落在 x=0 上（64 列的像素中心是
 * -0.015625 与 0.015625），因此左右各 32 列，期望图按列号判。 */
#define OPT_SREF_HLSL_VS_HALF \
   "float4 vs_half(uint id : SV_VertexID) : SV_Position {\n" \
   "  float2 p[6] = { float2(-1.0f, -1.0f), float2(-1.0f, 1.0f), float2(0.0f, -1.0f),\n" \
   "                  float2(0.0f, -1.0f), float2(-1.0f, 1.0f), float2(0.0f, 1.0f) };\n" \
   "  return float4(p[id], 0.0f, 1.0f);\n" \
   "}\n"

/* SV_StencilRef 是 D3D11.1 的像素着色器输出：模板操作 REPLACE 用它当写入值。 */
#define OPT_SREF_HLSL_PS_REF \
   "struct PSOut { float4 c : SV_Target; uint s : SV_StencilRef; };\n" \
   "PSOut ps_ref(float4 p : SV_Position) {\n" \
   "  PSOut o;\n" \
   "  o.c = float4(0.25f, 0.75f, 0.0f, 1.0f);\n" \
   "  o.s = 90;\n" \
   "  return o;\n" \
   "}\n"

#define OPT_SREF_HLSL_PS_B \
   "float4 ps_b(float4 p : SV_Position) : SV_Target {\n" \
   "  return float4(0.75f, 0.25f, 0.5f, 1.0f);\n" \
   "}\n"

/* 期望图：左 32 列是第二遍的颜色，右 32 列停在清屏黑。 */
static void
opt_sref_expect(uint8_t *out)
{
   for (unsigned y = 0; y < OPT_SREF_H; y++) {
      for (unsigned x = 0; x < OPT_SREF_W; x++) {
         const size_t o = ((size_t)y * OPT_SREF_W + x) * 4u;
         if (x < OPT_SREF_W / 2u) {
            out[o + 0] = OPT_SREF_B_R;
            out[o + 1] = OPT_SREF_B_G;
            out[o + 2] = OPT_SREF_B_B;
         } else {
            out[o + 0] = 0;
            out[o + 1] = 0;
            out[o + 2] = 0;
         }
         out[o + 3] = 0xFFu;
      }
   }
}

static int
opt_sref_side(pdev_t *d, opt_sref_res *r)
{
   ID3D11Texture2D *rt = NULL, *depth = NULL;
   ID3D11RenderTargetView *rtv = NULL;
   ID3D11DepthStencilView *dsv = NULL;
   ID3D11VertexShader *vs_half = NULL, *vs_full = NULL;
   ID3D11PixelShader *ps_ref = NULL, *ps_b = NULL;
   ID3D11DepthStencilState *dss_write = NULL, *dss_test = NULL;
   ID3D11RasterizerState *rs = NULL;
   D3D11_DEPTH_STENCIL_DESC dd;
   D3D11_RASTERIZER_DESC rd;
   D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)OPT_SREF_W, (float)OPT_SREF_H, 0.0f, 1.0f };
   const float black[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
   HRESULT read_hr = S_OK;
   memset(r, 0, sizeof(*r));

   r->stage = "CreateTexture2D(color)";
   rt = mk_tex2d(d, DXGI_FORMAT_R8G8B8A8_UNORM, OPT_SREF_W, OPT_SREF_H, 1, D3D11_BIND_RENDER_TARGET, NULL, &r->hr);
   if (!rt) {
      goto fail;
   }
   r->stage = "CreateRenderTargetView";
   r->hr = d->dev->lpVtbl->CreateRenderTargetView(d->dev, (ID3D11Resource *)rt, NULL, &rtv);
   if (FAILED(r->hr) || !rtv) {
      goto fail;
   }
   /* D24_UNORM_S8_UINT：11_0 起必须支持深度模板，模板部分由 8 位。 */
   r->stage = "CreateTexture2D(depth-stencil)";
   depth = mk_tex2d(d, DXGI_FORMAT_D24_UNORM_S8_UINT, OPT_SREF_W, OPT_SREF_H, 1, D3D11_BIND_DEPTH_STENCIL, NULL,
                    &r->hr);
   if (!depth) {
      goto fail;
   }
   r->stage = "CreateDepthStencilView";
   r->hr = d->dev->lpVtbl->CreateDepthStencilView(d->dev, (ID3D11Resource *)depth, NULL, &dsv);
   if (FAILED(r->hr) || !dsv) {
      goto fail;
   }

   r->stage = "CreateVertexShader(vs_half)";
   r->hr = d->dev->lpVtbl->CreateVertexShader(d->dev, g_opt_sref_vs_half->lpVtbl->GetBufferPointer(g_opt_sref_vs_half),
                                              g_opt_sref_vs_half->lpVtbl->GetBufferSize(g_opt_sref_vs_half), NULL,
                                              &vs_half);
   if (FAILED(r->hr) || !vs_half) {
      goto fail;
   }
   r->stage = "CreateVertexShader(vs_full)";
   r->hr = d->dev->lpVtbl->CreateVertexShader(d->dev, g_opt_sref_vs_full->lpVtbl->GetBufferPointer(g_opt_sref_vs_full),
                                              g_opt_sref_vs_full->lpVtbl->GetBufferSize(g_opt_sref_vs_full), NULL,
                                              &vs_full);
   if (FAILED(r->hr) || !vs_full) {
      goto fail;
   }
   r->stage = "CreatePixelShader(ps_ref)";
   r->hr = d->dev->lpVtbl->CreatePixelShader(d->dev, g_opt_sref_ps_ref->lpVtbl->GetBufferPointer(g_opt_sref_ps_ref),
                                             g_opt_sref_ps_ref->lpVtbl->GetBufferSize(g_opt_sref_ps_ref), NULL, &ps_ref);
   if (FAILED(r->hr) || !ps_ref) {
      goto fail;
   }
   r->stage = "CreatePixelShader(ps_b)";
   r->hr = d->dev->lpVtbl->CreatePixelShader(d->dev, g_opt_sref_ps_b->lpVtbl->GetBufferPointer(g_opt_sref_ps_b),
                                             g_opt_sref_ps_b->lpVtbl->GetBufferSize(g_opt_sref_ps_b), NULL, &ps_b);
   if (FAILED(r->hr) || !ps_b) {
      goto fail;
   }

   /* 深度测试关掉：两遍的几何互相重叠，画序就决定颜色。模板写只在第一遍打开。 */
   r->stage = "CreateDepthStencilState(REPLACE)";
   memset(&dd, 0, sizeof(dd));
   dd.DepthEnable = FALSE;
   dd.StencilEnable = TRUE;
   dd.StencilReadMask = 0xFFu;
   dd.StencilWriteMask = 0xFFu;
   dd.FrontFace.StencilFunc = D3D11_COMPARISON_ALWAYS;
   dd.FrontFace.StencilDepthFailOp = D3D11_STENCIL_OP_KEEP;
   dd.FrontFace.StencilFailOp = D3D11_STENCIL_OP_KEEP;
   dd.FrontFace.StencilPassOp = D3D11_STENCIL_OP_REPLACE;
   dd.BackFace = dd.FrontFace;
   r->hr = d->dev->lpVtbl->CreateDepthStencilState(d->dev, &dd, &dss_write);
   if (FAILED(r->hr) || !dss_write) {
      goto fail;
   }
   r->stage = "CreateDepthStencilState(EQUAL)";
   memset(&dd, 0, sizeof(dd));
   dd.DepthEnable = FALSE;
   dd.StencilEnable = TRUE;
   dd.StencilReadMask = 0xFFu;
   dd.StencilWriteMask = 0x00u;
   dd.FrontFace.StencilFunc = D3D11_COMPARISON_EQUAL;
   dd.FrontFace.StencilPassOp = D3D11_STENCIL_OP_KEEP;
   dd.FrontFace.StencilFailOp = D3D11_STENCIL_OP_KEEP;
   dd.FrontFace.StencilDepthFailOp = D3D11_STENCIL_OP_KEEP;
   dd.BackFace = dd.FrontFace;
   r->hr = d->dev->lpVtbl->CreateDepthStencilState(d->dev, &dd, &dss_test);
   if (FAILED(r->hr) || !dss_test) {
      goto fail;
   }

   r->stage = "CreateRasterizerState";
   memset(&rd, 0, sizeof(rd));
   rd.FillMode = D3D11_FILL_SOLID;
   rd.CullMode = D3D11_CULL_NONE;
   rd.DepthClipEnable = TRUE;
   r->hr = d->dev->lpVtbl->CreateRasterizerState(d->dev, &rd, &rs);
   if (FAILED(r->hr) || !rs) {
      goto fail;
   }

   r->stage = "Draw";
   d->ctx->lpVtbl->RSSetState(d->ctx, rs);
   d->ctx->lpVtbl->RSSetViewports(d->ctx, 1, &vp);
   d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   d->ctx->lpVtbl->OMSetRenderTargets(d->ctx, 1, &rtv, dsv);
   d->ctx->lpVtbl->ClearRenderTargetView(d->ctx, rtv, black);
   d->ctx->lpVtbl->ClearDepthStencilView(d->ctx, dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
   /* 第一遍 API 参考值保持 0，第二遍只有像素着色器写出的 90 才能通过。 */
   d->ctx->lpVtbl->OMSetDepthStencilState(d->ctx, dss_write, 0);
   d->ctx->lpVtbl->VSSetShader(d->ctx, vs_half, NULL, 0);
   d->ctx->lpVtbl->PSSetShader(d->ctx, ps_ref, NULL, 0);
   d->ctx->lpVtbl->Draw(d->ctx, 6, 0);
   d->ctx->lpVtbl->OMSetDepthStencilState(d->ctx, dss_test, OPT_SREF_REF);
   d->ctx->lpVtbl->VSSetShader(d->ctx, vs_full, NULL, 0);
   d->ctx->lpVtbl->PSSetShader(d->ctx, ps_b, NULL, 0);
   d->ctx->lpVtbl->Draw(d->ctx, 3, 0);
   /* 解绑，下面的读回不让上一次的 RTV/DSV 继续挂着 */
   d->ctx->lpVtbl->OMSetRenderTargets(d->ctx, 0, NULL, NULL);
   d->ctx->lpVtbl->OMSetDepthStencilState(d->ctx, NULL, 0);

   r->stage = "readback";
   {
      rb_t rb;
      memset(&rb, 0, sizeof(rb));
      if (!readback_tex2d(d->dev, d->ctx, rt, &rb, &read_hr)) {
         r->hr = read_hr;
         goto fail;
      }
      r->color = malloc(OPT_SREF_BYTES);
      if (!r->color) {
         r->hr = E_OUTOFMEMORY;
         free(rb.data);
         goto fail;
      }
      if (rb.row_pitch < (SIZE_T)OPT_SREF_W * 4u) {
         r->hr = E_INVALIDARG;
         free(rb.data);
         goto fail;
      }
      for (unsigned y = 0; y < OPT_SREF_H; y++) {
         memcpy(r->color + (SIZE_T)y * OPT_SREF_W * 4u, rb.data + (SIZE_T)y * rb.row_pitch,
                (SIZE_T)OPT_SREF_W * 4u);
      }
      free(rb.data);
   }

   if (rs) {
      rs->lpVtbl->Release(rs);
   }
   if (dss_test) {
      dss_test->lpVtbl->Release(dss_test);
   }
   if (dss_write) {
      dss_write->lpVtbl->Release(dss_write);
   }
   if (ps_b) {
      ps_b->lpVtbl->Release(ps_b);
   }
   if (ps_ref) {
      ps_ref->lpVtbl->Release(ps_ref);
   }
   if (vs_full) {
      vs_full->lpVtbl->Release(vs_full);
   }
   if (vs_half) {
      vs_half->lpVtbl->Release(vs_half);
   }
   if (dsv) {
      dsv->lpVtbl->Release(dsv);
   }
   if (depth) {
      depth->lpVtbl->Release(depth);
   }
   if (rtv) {
      rtv->lpVtbl->Release(rtv);
   }
   if (rt) {
      rt->lpVtbl->Release(rt);
   }
   return 1;

fail:
   if (rs) {
      rs->lpVtbl->Release(rs);
   }
   if (dss_test) {
      dss_test->lpVtbl->Release(dss_test);
   }
   if (dss_write) {
      dss_write->lpVtbl->Release(dss_write);
   }
   if (ps_b) {
      ps_b->lpVtbl->Release(ps_b);
   }
   if (ps_ref) {
      ps_ref->lpVtbl->Release(ps_ref);
   }
   if (vs_full) {
      vs_full->lpVtbl->Release(vs_full);
   }
   if (vs_half) {
      vs_half->lpVtbl->Release(vs_half);
   }
   if (dsv) {
      dsv->lpVtbl->Release(dsv);
   }
   if (depth) {
      depth->lpVtbl->Release(depth);
   }
   if (rtv) {
      rtv->lpVtbl->Release(rtv);
   }
   if (rt) {
      rt->lpVtbl->Release(rt);
   }
   free(r->color);
   r->color = NULL;
   return 0;
}

static void
t_opt_sref(pdev_t *dut, pdev_t *ref)
{
   D3D11_FEATURE_DATA_D3D11_OPTIONS2 o2d, o2r;
   opt_sref_res a = { 0 }, b = { 0 };
   uint8_t exp[OPT_SREF_BYTES];
   cmp_t r;
   char det[240] = "";
   HRESULT hr;
   int ok = 1, ds, rs;

   g_step = "opt_sref shader compile";
   g_opt_sref_vs_half = compile_hlsl(OPT_SREF_HLSL_VS_HALF, "vs_half", "vs_5_0");
   g_opt_sref_vs_full = compile_hlsl(HLSL_VS_FULL, "vs_full", "vs_5_0");
   g_opt_sref_ps_ref = compile_hlsl(OPT_SREF_HLSL_PS_REF, "ps_ref", "ps_5_0");
   g_opt_sref_ps_b = compile_hlsl(OPT_SREF_HLSL_PS_B, "ps_b", "ps_5_0");
   if (!g_opt_sref_vs_half || !g_opt_sref_vs_full || !g_opt_sref_ps_ref || !g_opt_sref_ps_b) {
      test_skip("opt_sref", "no D3DCompile / shader compile failed, see line above");
      goto done;
   }

   g_step = "opt_sref dut OPTIONS2";
   hr = dut->dev->lpVtbl->CheckFeatureSupport(dut->dev, D3D11_FEATURE_D3D11_OPTIONS2, &o2d, (UINT)sizeof(o2d));
   if (FAILED(hr)) {
      snprintf(det, sizeof(det), "dut D3D11_OPTIONS2 query failed hr=0x%08lx", (unsigned long)hr);
      test_skip("opt_sref", det);
      goto done;
   }
   if (!o2d.PSSpecifiedStencilRefSupported) {
      test_skip("opt_sref", "dut PSSpecifiedStencilRefSupported=0");
      goto done;
   }
   hr = ref->dev->lpVtbl->CheckFeatureSupport(ref->dev, D3D11_FEATURE_D3D11_OPTIONS2, &o2r, (UINT)sizeof(o2r));
   if (FAILED(hr)) {
      snprintf(det, sizeof(det), "ref D3D11_OPTIONS2 query failed hr=0x%08lx", (unsigned long)hr);
      test_fail("opt_sref", det);
      goto done;
   }
   if (!o2r.PSSpecifiedStencilRefSupported) {
      test_skip("opt_sref", "ref PSSpecifiedStencilRefSupported=0");
      goto done;
   }

   g_step = "opt_sref dut";
   ds = opt_sref_side(dut, &a);
   g_step = "opt_sref ref";
   rs = opt_sref_side(ref, &b);
   if (!ds) {
      snprintf(det, sizeof(det), "dut %s failed hr=0x%08lx", a.stage, (unsigned long)a.hr);
      test_fail("opt_sref", det);
      goto done;
   }

   opt_sref_expect(exp);
   cmp_tex_rows(a.color, OPT_SREF_W * 4u, exp, OPT_SREF_W * 4u, OPT_SREF_W, OPT_SREF_H, 0, &r);
   if (!r.ok) {
      snprintf(det, sizeof(det), "dut vs expected pixel %zu: got 0x%02x want 0x%02x", r.pos / 4u, r.got, r.want);
      ok = 0;
   }
   if (ok && rs) {
      cmp_tex_rows(a.color, OPT_SREF_W * 4u, b.color, OPT_SREF_W * 4u, OPT_SREF_W, OPT_SREF_H, 0, &r);
      if (!r.ok) {
         snprintf(det, sizeof(det), "dut vs ref pixel %zu: got 0x%02x want 0x%02x", r.pos / 4u, r.got, r.want);
         ok = 0;
      }
   }
   if (ok) {
      if (rs) {
         test_pass("opt_sref", "ps_5_0 write SV_StencilRef=90 -> REPLACE -> EQUAL test, 16384 bytes match expected");
      } else {
         snprintf(det, sizeof(det), "dut only; ref %s failed hr=0x%08lx", b.stage, (unsigned long)b.hr);
         printf("    NOTE: opt_sref ref not run: %s\n", det);
         fflush(stdout);
         test_pass("opt_sref", det);
      }
   } else {
      test_fail("opt_sref", det);
   }
done:
   free(a.color);
   free(b.color);
   if (g_opt_sref_ps_b) {
      g_opt_sref_ps_b->lpVtbl->Release(g_opt_sref_ps_b);
      g_opt_sref_ps_b = NULL;
   }
   if (g_opt_sref_ps_ref) {
      g_opt_sref_ps_ref->lpVtbl->Release(g_opt_sref_ps_ref);
      g_opt_sref_ps_ref = NULL;
   }
   if (g_opt_sref_vs_full) {
      g_opt_sref_vs_full->lpVtbl->Release(g_opt_sref_vs_full);
      g_opt_sref_vs_full = NULL;
   }
   if (g_opt_sref_vs_half) {
      g_opt_sref_vs_half->lpVtbl->Release(g_opt_sref_vs_half);
      g_opt_sref_vs_half = NULL;
   }
}

/* ---- opt_tuav_set 与 opt_tuav_opt ------------------------------------------------------------------ */

/* 有类型 UAV 读：15 个成组格式各一张 8×8 纹理，计算着色器用 RWTexture2D 读每个纹素，把读到的值按
 * 下面的约定写进 64 个 uint4（结构化缓冲，步长 16）。输出统一成 uint4，是为了让 1、2、3、4 个分量
 * 与 float/uint/sint/UNORM/SNORM 五种解释共用一条比对路径：
 *   - float 格式写值本身的位样（asuint）；
 *   - uint / sint 写整数本身（sint 按 asuint 补码）；
 *   - UNORM / SNORM 在读回后由着色器乘满量程、四舍五入回整数码，比对整数码（避免两种实现的
 *     浮点换算差最后一位）；
 *   - 少的分量补 0。
 * 初值只用能精确表示的值（0、1、2、-1、0.5；UNORM/SNORM 用 0、1、满量程及其邻值），因此 CPU 期望值
 * 与设备读回应当逐位相同。 */
#define OPT_TUAV_DIM 8u
#define OPT_TUAV_N 64u
#define OPT_TUAV_BYTES (OPT_TUAV_N * 16u)
#define OPT_TUAV_WORDS (OPT_TUAV_BYTES / 4u)

enum {
   OPT_TUAV_F = 0, /* float */
   OPT_TUAV_U,     /* uint */
   OPT_TUAV_I,     /* sint */
   OPT_TUAV_UN,    /* UNORM */
   OPT_TUAV_SN,    /* SNORM */
};

typedef struct {
   const char *name;
   DXGI_FORMAT fmt;
   unsigned char comps;
   unsigned char kind;
   unsigned char group;   /* 1 = 15 个成组格式（opt_tuav_set），2 = 其余（opt_tuav_opt） */
   unsigned char compare; /* 0 = 只打印位表，不运行读回 */
   unsigned char bits[4]; /* 每个分量的位数；R10G10B10A2 的最后一个是 2 */
} opt_tuav_fmt_t;

/* 40 个 11_0 有类型 UAV 写格式（docs/d3d11/uav/format-caps/README.md）。前 15 个是
 * TypedUAVLoadAdditionalFormats 为真时保证可读的附加格式。A8_UNORM 的 typed load 按 (0,0,0,A) 返回，
 * 用 float4 读 .w，再写入结构化结果的 x 分量按 8 位码比对。 */
static const opt_tuav_fmt_t g_opt_tuav_fmts[] = {
   { "R32G32B32A32_FLOAT", DXGI_FORMAT_R32G32B32A32_FLOAT, 4, OPT_TUAV_F, 1, 1, { 32, 32, 32, 32 } },
   { "R32G32B32A32_UINT", DXGI_FORMAT_R32G32B32A32_UINT, 4, OPT_TUAV_U, 1, 1, { 32, 32, 32, 32 } },
   { "R32G32B32A32_SINT", DXGI_FORMAT_R32G32B32A32_SINT, 4, OPT_TUAV_I, 1, 1, { 32, 32, 32, 32 } },
   { "R16G16B16A16_FLOAT", DXGI_FORMAT_R16G16B16A16_FLOAT, 4, OPT_TUAV_F, 1, 1, { 16, 16, 16, 16 } },
   { "R16G16B16A16_UINT", DXGI_FORMAT_R16G16B16A16_UINT, 4, OPT_TUAV_U, 1, 1, { 16, 16, 16, 16 } },
   { "R16G16B16A16_SINT", DXGI_FORMAT_R16G16B16A16_SINT, 4, OPT_TUAV_I, 1, 1, { 16, 16, 16, 16 } },
   { "R8G8B8A8_UNORM", DXGI_FORMAT_R8G8B8A8_UNORM, 4, OPT_TUAV_UN, 1, 1, { 8, 8, 8, 8 } },
   { "R8G8B8A8_UINT", DXGI_FORMAT_R8G8B8A8_UINT, 4, OPT_TUAV_U, 1, 1, { 8, 8, 8, 8 } },
   { "R8G8B8A8_SINT", DXGI_FORMAT_R8G8B8A8_SINT, 4, OPT_TUAV_I, 1, 1, { 8, 8, 8, 8 } },
   { "R16_FLOAT", DXGI_FORMAT_R16_FLOAT, 1, OPT_TUAV_F, 1, 1, { 16, 0, 0, 0 } },
   { "R16_UINT", DXGI_FORMAT_R16_UINT, 1, OPT_TUAV_U, 1, 1, { 16, 0, 0, 0 } },
   { "R16_SINT", DXGI_FORMAT_R16_SINT, 1, OPT_TUAV_I, 1, 1, { 16, 0, 0, 0 } },
   { "R8_UNORM", DXGI_FORMAT_R8_UNORM, 1, OPT_TUAV_UN, 1, 1, { 8, 0, 0, 0 } },
   { "R8_UINT", DXGI_FORMAT_R8_UINT, 1, OPT_TUAV_U, 1, 1, { 8, 0, 0, 0 } },
   { "R8_SINT", DXGI_FORMAT_R8_SINT, 1, OPT_TUAV_I, 1, 1, { 8, 0, 0, 0 } },

   { "R16G16B16A16_UNORM", DXGI_FORMAT_R16G16B16A16_UNORM, 4, OPT_TUAV_UN, 2, 1, { 16, 16, 16, 16 } },
   { "R16G16B16A16_SNORM", DXGI_FORMAT_R16G16B16A16_SNORM, 4, OPT_TUAV_SN, 2, 1, { 16, 16, 16, 16 } },
   { "R32G32_FLOAT", DXGI_FORMAT_R32G32_FLOAT, 2, OPT_TUAV_F, 2, 1, { 32, 32, 0, 0 } },
   { "R32G32_UINT", DXGI_FORMAT_R32G32_UINT, 2, OPT_TUAV_U, 2, 1, { 32, 32, 0, 0 } },
   { "R32G32_SINT", DXGI_FORMAT_R32G32_SINT, 2, OPT_TUAV_I, 2, 1, { 32, 32, 0, 0 } },
   { "R10G10B10A2_UNORM", DXGI_FORMAT_R10G10B10A2_UNORM, 4, OPT_TUAV_UN, 2, 1, { 10, 10, 10, 2 } },
   { "R10G10B10A2_UINT", DXGI_FORMAT_R10G10B10A2_UINT, 4, OPT_TUAV_U, 2, 1, { 10, 10, 10, 2 } },
   { "R11G11B10_FLOAT", DXGI_FORMAT_R11G11B10_FLOAT, 3, OPT_TUAV_F, 2, 1, { 11, 11, 10, 0 } },
   { "R8G8B8A8_SNORM", DXGI_FORMAT_R8G8B8A8_SNORM, 4, OPT_TUAV_SN, 2, 1, { 8, 8, 8, 8 } },
   { "R16G16_FLOAT", DXGI_FORMAT_R16G16_FLOAT, 2, OPT_TUAV_F, 2, 1, { 16, 16, 0, 0 } },
   { "R16G16_UNORM", DXGI_FORMAT_R16G16_UNORM, 2, OPT_TUAV_UN, 2, 1, { 16, 16, 0, 0 } },
   { "R16G16_UINT", DXGI_FORMAT_R16G16_UINT, 2, OPT_TUAV_U, 2, 1, { 16, 16, 0, 0 } },
   { "R16G16_SNORM", DXGI_FORMAT_R16G16_SNORM, 2, OPT_TUAV_SN, 2, 1, { 16, 16, 0, 0 } },
   { "R16G16_SINT", DXGI_FORMAT_R16G16_SINT, 2, OPT_TUAV_I, 2, 1, { 16, 16, 0, 0 } },
   { "R32_FLOAT", DXGI_FORMAT_R32_FLOAT, 1, OPT_TUAV_F, 2, 1, { 32, 0, 0, 0 } },
   { "R32_UINT", DXGI_FORMAT_R32_UINT, 1, OPT_TUAV_U, 2, 1, { 32, 0, 0, 0 } },
   { "R32_SINT", DXGI_FORMAT_R32_SINT, 1, OPT_TUAV_I, 2, 1, { 32, 0, 0, 0 } },
   { "R8G8_UNORM", DXGI_FORMAT_R8G8_UNORM, 2, OPT_TUAV_UN, 2, 1, { 8, 8, 0, 0 } },
   { "R8G8_UINT", DXGI_FORMAT_R8G8_UINT, 2, OPT_TUAV_U, 2, 1, { 8, 8, 0, 0 } },
   { "R8G8_SNORM", DXGI_FORMAT_R8G8_SNORM, 2, OPT_TUAV_SN, 2, 1, { 8, 8, 0, 0 } },
   { "R8G8_SINT", DXGI_FORMAT_R8G8_SINT, 2, OPT_TUAV_I, 2, 1, { 8, 8, 0, 0 } },
   { "R16_UNORM", DXGI_FORMAT_R16_UNORM, 1, OPT_TUAV_UN, 2, 1, { 16, 0, 0, 0 } },
   { "R16_SNORM", DXGI_FORMAT_R16_SNORM, 1, OPT_TUAV_SN, 2, 1, { 16, 0, 0, 0 } },
   { "R8_SNORM", DXGI_FORMAT_R8_SNORM, 1, OPT_TUAV_SN, 2, 1, { 8, 0, 0, 0 } },
   { "A8_UNORM", DXGI_FORMAT_A8_UNORM, 1, OPT_TUAV_UN, 2, 1, { 8, 0, 0, 0 } },
};

#define OPT_TUAV_FMT_COUNT (sizeof(g_opt_tuav_fmts) / sizeof(g_opt_tuav_fmts[0]))

/* 每个分量的满量程与有符号满量程。32 位时移位会溢出，单独给值。 */
static uint32_t
opt_tuav_max(const opt_tuav_fmt_t *f, unsigned c)
{
   const unsigned n = f->bits[c];
   return n == 32u ? 0xFFFFFFFFu : (1u << n) - 1u;
}

static int32_t
opt_tuav_smax(const opt_tuav_fmt_t *f, unsigned c)
{
   const unsigned n = f->bits[c];
   if (n == 0u) {
      return 0;
   }
   return n == 32u ? 0x7FFFFFFF : (int32_t)((1u << (n - 1u)) - 1u);
}

/* 初值里每个纹素、每个分量的取值序号：四种取值轮流，避免整张纹理同一个值。 */
static unsigned
opt_tuav_pick(unsigned texel, unsigned c)
{
   return (texel * 3u + c * 5u) & 3u;
}

/* float 分量的初值。R11G11B10 只有无符号小数，用 0.5 代替 -1。 */
static float
opt_tuav_fval(const opt_tuav_fmt_t *f, unsigned texel, unsigned c)
{
   static const float signed_vals[4] = { 0.0f, 1.0f, 2.0f, -1.0f };
   static const float unsigned_vals[4] = { 0.0f, 1.0f, 2.0f, 0.5f };
   return (f->fmt == DXGI_FORMAT_R11G11B10_FLOAT ? unsigned_vals : signed_vals)[opt_tuav_pick(texel, c)];
}

/* 整数分量（uint / sint / UNORM / SNORM）的取值；UNORM/SNORM 返回的是原始码，着色器把它还原成码。 */
static int64_t
opt_tuav_code(const opt_tuav_fmt_t *f, unsigned texel, unsigned c)
{
   const uint32_t mx = opt_tuav_max(f, c);
   const int32_t smx = opt_tuav_smax(f, c);
   switch (opt_tuav_pick(texel, c)) {
   case 0:
      return 0;
   case 1:
      return f->kind == OPT_TUAV_SN || f->kind == OPT_TUAV_I ? (int64_t)smx : (int64_t)mx;
   case 2:
      return f->kind == OPT_TUAV_I || f->kind == OPT_TUAV_SN ? -1 : 1;
   default:
      return f->kind == OPT_TUAV_I || f->kind == OPT_TUAV_SN ? -(int64_t)smx
                                                             : (int64_t)(mx > 1u ? mx - 1u : 0u);
   }
}

static uint32_t
opt_tuav_fbits(float v)
{
   uint32_t b;
   memcpy(&b, &v, sizeof(b));
   return b;
}

/* 浮点转半精度。初值只用 0、±1、±2、±0.5，都是半精度能精确表示的值，因此这里不处理舍入与
 * 非规格化数，只按指数的偏移换算。 */
static uint16_t
opt_tuav_f32_to_f16(float v)
{
   uint32_t b;
   memcpy(&b, &v, sizeof(b));
   const uint16_t sign = (uint16_t)((b >> 16) & 0x8000u);
   if ((b & 0x7FFFFFFFu) == 0u) {
      return sign;
   }
   const int e = (int)((b >> 23) & 0xFFu) - 127;
   return (uint16_t)(sign | (uint16_t)((e + 15) << 10) | (uint16_t)((b >> 13) & 0x3FFu));
}

/* R11G11B10 的小数编码：指数偏移 15，尾数 R/G 6 位、B 5 位。初值 0、1、2、0.5 都能精确表示。 */
static uint32_t
opt_tuav_mini(float v, unsigned mant_bits)
{
   if (v == 0.0f) {
      return 0;
   }
   int e;
   const float m = frexpf(v, &e); /* v = m * 2^e，m 在 [0.5, 1) */
   const unsigned ex = (unsigned)(e - 1 + 15);
   const unsigned mant = (unsigned)((m * 2.0f - 1.0f) * (float)(1u << mant_bits) + 0.5f);
   return (ex << mant_bits) | (mant & ((1u << mant_bits) - 1u));
}

/* 每个纹素的字节数。R10G10B10A2 与 R11G11B10 是打包的 32 位，不能按分量位数求和。 */
static unsigned
opt_tuav_bpp(const opt_tuav_fmt_t *f)
{
   if (f->fmt == DXGI_FORMAT_R10G10B10A2_UNORM || f->fmt == DXGI_FORMAT_R10G10B10A2_UINT ||
       f->fmt == DXGI_FORMAT_R11G11B10_FLOAT) {
      return 4;
   }
   unsigned bpp = 0;
   for (unsigned c = 0; c < f->comps; c++) {
      bpp += f->bits[c] / 8u;
   }
   return bpp;
}

/* 原始码写进字节。16 位与 8 位按二补码截取；着色器读回的是按分量宽度解释的值。 */
static void
opt_tuav_store(uint8_t *p, unsigned nbits, int64_t code)
{
   if (nbits == 32u) {
      uint32_t v = (uint32_t)code;
      memcpy(p, &v, 4);
   } else if (nbits == 16u) {
      uint16_t v = (uint16_t)(code & 0xFFFF);
      memcpy(p, &v, 2);
   } else {
      p[0] = (uint8_t)(code & 0xFF);
   }
}

/* 填一张纹理的初值。R11G11B10 与 R10G10B10A2 逐个打包；其余格式按分量顺序写。 */
static void
opt_tuav_init(const opt_tuav_fmt_t *f, uint8_t *out)
{
   const unsigned bpp = opt_tuav_bpp(f);
   for (unsigned t = 0; t < OPT_TUAV_N; t++) {
      uint8_t *px = out + (size_t)t * bpp;
      if (f->fmt == DXGI_FORMAT_R10G10B10A2_UNORM || f->fmt == DXGI_FORMAT_R10G10B10A2_UINT) {
         uint32_t w = 0;
         unsigned shift = 0;
         for (unsigned c = 0; c < 4u; c++) {
            const unsigned n = f->bits[c];
            const uint32_t code = (uint32_t)opt_tuav_code(f, t, c) & ((1u << n) - 1u);
            w |= code << shift;
            shift += n;
         }
         memcpy(px, &w, 4);
      } else if (f->fmt == DXGI_FORMAT_R11G11B10_FLOAT) {
         const uint32_t w = opt_tuav_mini(opt_tuav_fval(f, t, 0), 6) |
                            (opt_tuav_mini(opt_tuav_fval(f, t, 1), 6) << 11) |
                            (opt_tuav_mini(opt_tuav_fval(f, t, 2), 5) << 22);
         memcpy(px, &w, 4);
      } else {
         for (unsigned c = 0; c < f->comps; c++) {
            if (f->kind == OPT_TUAV_F) {
               if (f->bits[c] == 32u) {
                  const uint32_t bits = opt_tuav_fbits(opt_tuav_fval(f, t, c));
                  memcpy(px + (size_t)c * 4u, &bits, 4);
               } else {
                  const uint16_t bits = opt_tuav_f32_to_f16(opt_tuav_fval(f, t, c));
                  memcpy(px + (size_t)c * 2u, &bits, 2);
               }
            } else {
               opt_tuav_store(px + (size_t)c * (f->bits[c] / 8u), f->bits[c], opt_tuav_code(f, t, c));
            }
         }
      }
   }
}

/* CPU 期望：着色器应当写进结构化缓冲的 64 个 uint4。 */
static void
opt_tuav_words(const opt_tuav_fmt_t *f, uint32_t *out)
{
   for (unsigned t = 0; t < OPT_TUAV_N; t++) {
      for (unsigned c = 0; c < 4u; c++) {
         uint32_t w = 0;
         if (c < f->comps) {
            if (f->kind == OPT_TUAV_F) {
               w = opt_tuav_fbits(opt_tuav_fval(f, t, c));
            } else {
               const int64_t code = opt_tuav_code(f, t, c);
               w = f->kind == OPT_TUAV_I || f->kind == OPT_TUAV_SN ? (uint32_t)(int32_t)code : (uint32_t)code;
            }
         }
         out[t * 4u + c] = w;
      }
   }
}

/* 一个格式的着色器源码。元素类型按分量数与解释选；输出统一 uint4。
 * float 写位样；uint / sint 写整数；UNORM / SNORM 乘满量程四舍五入回码；缺的分量补 0。 */
static void
opt_tuav_hlsl(const opt_tuav_fmt_t *f, char *src, size_t srcn)
{
   const char *sc = f->kind == OPT_TUAV_U ? "uint" : f->kind == OPT_TUAV_I ? "int" : "float";
   const int alpha_only = f->fmt == DXGI_FORMAT_A8_UNORM;
   const unsigned load_comps = alpha_only ? 4u : f->comps;
   char elem[8];
   if (load_comps == 1u) {
      snprintf(elem, sizeof(elem), "%s", sc);
   } else {
      snprintf(elem, sizeof(elem), "%s%u", sc, load_comps);
   }

   const char *zero = f->kind == OPT_TUAV_U ? "0u" : f->kind == OPT_TUAV_I ? "0" : "0.0";
   char ch[4][8];
   if (load_comps == 1u) {
      snprintf(ch[0], sizeof(ch[0]), "v");
      for (unsigned c = 1; c < 4u; c++) {
         snprintf(ch[c], sizeof(ch[c]), "%s", zero);
      }
   } else {
      static const char *const swz[4] = { "v.x", "v.y", "v.z", "v.w" };
      for (unsigned c = 0; c < 4u; c++) {
         const char *component = c >= f->comps ? zero : alpha_only ? "v.w" : swz[c];
         snprintf(ch[c], sizeof(ch[c]), "%s", component);
      }
   }

   char mx[4][16];
   for (unsigned c = 0; c < 4u; c++) {
      const uint32_t m = f->kind == OPT_TUAV_SN ? (uint32_t)opt_tuav_smax(f, c) : opt_tuav_max(f, c);
      snprintf(mx[c], sizeof(mx[c]), "%u.0", (unsigned)m);
   }

   char expr[256];
   switch (f->kind) {
   case OPT_TUAV_F:
      snprintf(expr, sizeof(expr), "asuint(float4(%s, %s, %s, %s))", ch[0], ch[1], ch[2], ch[3]);
      break;
   case OPT_TUAV_U:
      snprintf(expr, sizeof(expr), "uint4(%s, %s, %s, %s)", ch[0], ch[1], ch[2], ch[3]);
      break;
   case OPT_TUAV_I:
      snprintf(expr, sizeof(expr), "asuint(int4(%s, %s, %s, %s))", ch[0], ch[1], ch[2], ch[3]);
      break;
   case OPT_TUAV_UN:
      snprintf(expr, sizeof(expr),
               "uint4(floor(%s*%s+0.5), floor(%s*%s+0.5), floor(%s*%s+0.5), floor(%s*%s+0.5))", ch[0], mx[0],
               ch[1], mx[1], ch[2], mx[2], ch[3], mx[3]);
      break;
   default: /* OPT_TUAV_SN */
      snprintf(expr, sizeof(expr), "asuint(int4(sr(%s,%s), sr(%s,%s), sr(%s,%s), sr(%s,%s)))", ch[0], mx[0], ch[1],
               mx[1], ch[2], mx[2], ch[3], mx[3]);
      break;
   }

   snprintf(src, srcn,
            "%s"
            "RWTexture2D<%s> g_tex : register(u0);\n"
            "RWStructuredBuffer<uint4> g_out : register(u1);\n"
            "[numthreads(8,8,1)]\n"
            "void opt_tuav(uint3 id : SV_DispatchThreadID) {\n"
            "  %s v = g_tex[id.xy];\n"
            "  g_out[id.y * 8u + id.x] = %s;\n"
            "}\n",
            f->kind == OPT_TUAV_SN
               ? "int sr(float v, float m) { return v >= 0.0 ? (int)(v * m + 0.5) : -(int)(-v * m + 0.5); }\n"
               : "",
            elem, elem, expr);
}

/* 一侧运行一个格式的读回。成功时 out 是 1024 字节（64 个 uint4）。 */
static int
opt_tuav_side(pdev_t *d, ID3DBlob *blob, const opt_tuav_fmt_t *f, rb_t *out, HRESULT *err, const char **stage)
{
   static uint8_t init[OPT_TUAV_N * 16u];
   D3D11_TEXTURE2D_DESC td;
   D3D11_SUBRESOURCE_DATA sd;
   ID3D11Texture2D *tex = NULL;
   ID3D11UnorderedAccessView *tuav = NULL, *buav = NULL;
   ID3D11Buffer *buf = NULL;
   ID3D11ComputeShader *cs = NULL;
   const unsigned bpp = opt_tuav_bpp(f);
   opt_tuav_init(f, init);

   *stage = "CreateTexture2D";
   memset(&td, 0, sizeof(td));
   td.Width = OPT_TUAV_DIM;
   td.Height = OPT_TUAV_DIM;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = f->fmt;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
   memset(&sd, 0, sizeof(sd));
   sd.pSysMem = init;
   sd.SysMemPitch = OPT_TUAV_DIM * bpp;
   sd.SysMemSlicePitch = sd.SysMemPitch * OPT_TUAV_DIM;
   *err = d->dev->lpVtbl->CreateTexture2D(d->dev, &td, &sd, &tex);
   if (FAILED(*err) || !tex) {
      goto fail;
   }
   *stage = "CreateUnorderedAccessView(texture)";
   tuav = mk_uav_tex2d(d, tex, err);
   if (!tuav) {
      goto fail;
   }
   *stage = "CreateBuffer";
   buf = mk_buffer(d, OPT_TUAV_BYTES, D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 16, NULL,
                   err);
   if (!buf) {
      goto fail;
   }
   *stage = "CreateUnorderedAccessView(buffer)";
   buav = mk_uav_struct(d, buf, OPT_TUAV_N, err);
   if (!buav) {
      goto fail;
   }
   *stage = "CreateComputeShader";
   cs = mk_cs(d, blob, err);
   if (!cs) {
      goto fail;
   }
   *stage = "Dispatch";
   {
      ID3D11UnorderedAccessView *uavs[2] = { tuav, buav };
      d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, 2, uavs, NULL);
      d->ctx->lpVtbl->CSSetShader(d->ctx, cs, NULL, 0);
      d->ctx->lpVtbl->Dispatch(d->ctx, 1, 1, 1);
   }
   cs_unbind_all(d);
   *stage = "readback";
   if (!readback_buffer(d->dev, d->ctx, buf, out, err)) {
      goto fail;
   }
   cs->lpVtbl->Release(cs);
   buav->lpVtbl->Release(buav);
   tuav->lpVtbl->Release(tuav);
   buf->lpVtbl->Release(buf);
   tex->lpVtbl->Release(tex);
   return 1;

fail:
   if (cs) {
      cs->lpVtbl->Release(cs);
   }
   if (buav) {
      buav->lpVtbl->Release(buav);
   }
   if (tuav) {
      tuav->lpVtbl->Release(tuav);
   }
   if (buf) {
      buf->lpVtbl->Release(buf);
   }
   if (tex) {
      tex->lpVtbl->Release(tex);
   }
   free(out->data);
   memset(out, 0, sizeof(*out));
   return 0;
}

/* -opt 的 15 个成组格式：TypedUAVLoadAdditionalFormats 为真时保证可读，逐个与期望值和参照侧比。 */
static void
t_opt_tuav_set(pdev_t *dut, pdev_t *ref)
{
   D3D11_FEATURE_DATA_D3D11_OPTIONS2 o2d, o2r;
   ID3DBlob *blobs[OPT_TUAV_FMT_COUNT] = { 0 };
   char src[1024] = "";
   char det[320] = "";
   uint32_t exp[OPT_TUAV_WORDS];
   HRESULT hr;
   int ok = 1, nset = 0, ncmp = 0;

   /* 软件屏上只打印 15 个成组格式的清单，不做读回比对：softpipe 按指令格式读有类型 UAV 时
    * 用 PIPE_FORMAT_NONE，读不出值。上板由 panfrost 判。 */
   if (opt_soft_screen()) {
      for (size_t i = 0; i < OPT_TUAV_FMT_COUNT; i++) {
         if (g_opt_tuav_fmts[i].group != 1u) {
            continue;
         }
         printf("    opt_tuav_set %-22s grouped format\n", g_opt_tuav_fmts[i].name);
      }
      fflush(stdout);
      test_skip("opt_tuav_set",
                "software screen reads typed UAV by instruction format, PIPE_FORMAT_NONE has no value");
      return;
   }

   g_step = "opt_tuav_set dut OPTIONS2";
   hr = dut->dev->lpVtbl->CheckFeatureSupport(dut->dev, D3D11_FEATURE_D3D11_OPTIONS2, &o2d, (UINT)sizeof(o2d));
   if (FAILED(hr)) {
      snprintf(det, sizeof(det), "dut D3D11_OPTIONS2 query failed hr=0x%08lx", (unsigned long)hr);
      test_skip("opt_tuav_set", det);
      return;
   }
   if (!o2d.TypedUAVLoadAdditionalFormats) {
      test_skip("opt_tuav_set", "dut TypedUAVLoadAdditionalFormats=0");
      return;
   }
   hr = ref->dev->lpVtbl->CheckFeatureSupport(ref->dev, D3D11_FEATURE_D3D11_OPTIONS2, &o2r, (UINT)sizeof(o2r));
   if (FAILED(hr) || !o2r.TypedUAVLoadAdditionalFormats) {
      snprintf(det, sizeof(det), "ref TypedUAVLoadAdditionalFormats=0 (query hr=0x%08lx)", (unsigned long)hr);
      test_skip("opt_tuav_set", det);
      return;
   }

   g_step = "opt_tuav_set shader compile";
   for (size_t i = 0; i < OPT_TUAV_FMT_COUNT; i++) {
      if (g_opt_tuav_fmts[i].group != 1u) {
         continue;
      }
      opt_tuav_hlsl(&g_opt_tuav_fmts[i], src, sizeof(src));
      blobs[i] = compile_hlsl(src, "opt_tuav", "cs_5_0");
      if (!blobs[i]) {
         snprintf(det, sizeof(det), "%s: no D3DCompile / shader compile failed", g_opt_tuav_fmts[i].name);
         test_skip("opt_tuav_set", det);
         goto done;
      }
   }

   for (size_t i = 0; i < OPT_TUAV_FMT_COUNT && ok; i++) {
      const opt_tuav_fmt_t *f = &g_opt_tuav_fmts[i];
      if (f->group != 1u) {
         continue;
      }
      rb_t a, b;
      const char *stage = "?";
      cmp_t r;
      memset(&a, 0, sizeof(a));
      memset(&b, 0, sizeof(b));
      nset++;
      g_step = "opt_tuav_set dut";
      if (!opt_tuav_side(dut, blobs[i], f, &a, &hr, &stage)) {
         snprintf(det, sizeof(det), "%s: dut %s failed hr=0x%08lx", f->name, stage, (unsigned long)hr);
         ok = 0;
         free(a.data);
         break;
      }
      g_step = "opt_tuav_set ref";
      if (!opt_tuav_side(ref, blobs[i], f, &b, &hr, &stage)) {
         printf("    NOTE: opt_tuav_set %s ref not run: %s failed hr=0x%08lx\n", f->name, stage, (unsigned long)hr);
         fflush(stdout);
         memset(&b, 0, sizeof(b));
      }
      opt_tuav_words(f, exp);
      cmp_bytes(a.data, exp, OPT_TUAV_BYTES, &r);
      if (!r.ok) {
         snprintf(det, sizeof(det), "%s: dut vs expected word %zu: got 0x%08x want 0x%08x", f->name, r.pos / 4u,
                  r.got, r.want);
         ok = 0;
      } else if (b.data) {
         cmp_bytes(a.data, b.data, OPT_TUAV_BYTES, &r);
         if (!r.ok) {
            snprintf(det, sizeof(det), "%s: dut vs ref word %zu: got 0x%08x want 0x%08x", f->name, r.pos / 4u, r.got,
                     r.want);
            ok = 0;
         }
      }
      if (b.data) {
         ncmp++;
      }
      free(a.data);
      free(b.data);
   }

   if (ok) {
      snprintf(det, sizeof(det), "%d grouped formats match expected, %d also compared with ref", nset, ncmp);
      test_pass("opt_tuav_set", det);
   } else {
      test_fail("opt_tuav_set", det);
   }
done:
   for (size_t i = 0; i < OPT_TUAV_FMT_COUNT; i++) {
      if (blobs[i]) {
         blobs[i]->lpVtbl->Release(blobs[i]);
      }
   }
}

/* 其余 25 个有类型 UAV 写格式：逐个查两边 FORMAT_SUPPORT2 的位表并打印；两边都报
 * UAV_TYPED_LOAD 的做同样的读回比对。本项目设备报了位但比对不同时判失败。 */
static void
t_opt_tuav_opt(pdev_t *dut, pdev_t *ref)
{
   char det[320] = "";
   char src[1024] = "";
   uint32_t exp[OPT_TUAV_WORDS];
   int unknown = 0, compared = 0, ref_na = 0, mism = 0, printed = 0;
   const int soft = opt_soft_screen();

   for (size_t i = 0; i < OPT_TUAV_FMT_COUNT && !mism; i++) {
      const opt_tuav_fmt_t *f = &g_opt_tuav_fmts[i];
      D3D11_FEATURE_DATA_FORMAT_SUPPORT2 ds2, rs2;
      HRESULT dhr, rhr;
      if (f->group != 2u) {
         continue;
      }
      g_step = "opt_tuav_opt query FORMAT_SUPPORT2";
      memset(&ds2, 0, sizeof(ds2));
      memset(&rs2, 0, sizeof(rs2));
      ds2.InFormat = f->fmt;
      rs2.InFormat = f->fmt;
      dhr = dut->dev->lpVtbl->CheckFeatureSupport(dut->dev, D3D11_FEATURE_FORMAT_SUPPORT2, &ds2, (UINT)sizeof(ds2));
      rhr = ref->dev->lpVtbl->CheckFeatureSupport(ref->dev, D3D11_FEATURE_FORMAT_SUPPORT2, &rs2, (UINT)sizeof(rs2));
      printf("    opt_tuav_opt %-22s dut=0x%08x ref=0x%08x\n", f->name, ds2.OutFormatSupport2,
             rs2.OutFormatSupport2);
      fflush(stdout);
      printed++;
      if (FAILED(dhr) || FAILED(rhr)) {
         printf("    NOTE: opt_tuav_opt %s query failed dut hr=0x%08lx ref hr=0x%08lx\n", f->name,
                (unsigned long)dhr, (unsigned long)rhr);
         fflush(stdout);
         ref_na++;
         continue;
      }
      /* 软件屏上只打印位表，不做读回比对：softpipe 按指令格式读有类型 UAV 时用
       * PIPE_FORMAT_NONE，读不出值。上板由 panfrost 判。 */
      if (soft) {
         continue;
      }
      if (!f->compare) {
         continue;
      }
      const unsigned load = D3D11_FORMAT_SUPPORT2_UAV_TYPED_LOAD;
      const int dload = (ds2.OutFormatSupport2 & load) != 0;
      const int rload = (rs2.OutFormatSupport2 & load) != 0;
      if (!dload) {
         unknown++;
         continue;
      }
      if (!rload) {
         printf("    NOTE: opt_tuav_opt %s has UAV_TYPED_LOAD on dut only, not compared\n", f->name);
         fflush(stdout);
         ref_na++;
         continue;
      }

      ID3DBlob *blob;
      g_step = "opt_tuav_opt shader compile";
      opt_tuav_hlsl(f, src, sizeof(src));
      blob = compile_hlsl(src, "opt_tuav", "cs_5_0");
      if (!blob) {
         snprintf(det, sizeof(det), "%s: no D3DCompile / shader compile failed", f->name);
         mism++;
         break;
      }
      rb_t a, b;
      const char *stage = "?";
      HRESULT hr;
      cmp_t r;
      memset(&a, 0, sizeof(a));
      memset(&b, 0, sizeof(b));
      g_step = "opt_tuav_opt dut";
      if (!opt_tuav_side(dut, blob, f, &a, &hr, &stage)) {
         snprintf(det, sizeof(det), "%s: dut reports UAV_TYPED_LOAD but %s failed hr=0x%08lx", f->name, stage,
                  (unsigned long)hr);
         mism++;
         blob->lpVtbl->Release(blob);
         break;
      }
      g_step = "opt_tuav_opt ref";
      if (!opt_tuav_side(ref, blob, f, &b, &hr, &stage)) {
         printf("    NOTE: opt_tuav_opt %s ref not run: %s failed hr=0x%08lx\n", f->name, stage, (unsigned long)hr);
         fflush(stdout);
         memset(&b, 0, sizeof(b));
         ref_na++;
      }
      opt_tuav_words(f, exp);
      cmp_bytes(a.data, exp, OPT_TUAV_BYTES, &r);
      if (!r.ok) {
         snprintf(det, sizeof(det), "%s: dut vs expected word %zu: got 0x%08x want 0x%08x", f->name, r.pos / 4u,
                  r.got, r.want);
         mism++;
      } else if (b.data) {
         cmp_bytes(a.data, b.data, OPT_TUAV_BYTES, &r);
         if (!r.ok) {
            snprintf(det, sizeof(det), "%s: dut vs ref word %zu: got 0x%08x want 0x%08x", f->name, r.pos / 4u, r.got,
                     r.want);
            mism++;
         }
      }
      /* 参照侧没运行成时仍已与期望值比过，同样算一次有效比对 */
      compared++;
      free(a.data);
      free(b.data);
      blob->lpVtbl->Release(blob);
   }

   if (soft) {
      snprintf(det, sizeof(det),
               "software screen reads typed UAV by instruction format, PIPE_FORMAT_NONE has no value;"
               " %d bit tables printed",
               printed);
      test_skip("opt_tuav_opt", det);
   } else if (mism) {
      test_fail("opt_tuav_opt", det);
   } else if (compared == 0) {
      snprintf(det, sizeof(det),
               "no optional format with UAV_TYPED_LOAD on both sides (dut without the bit: %d, ref unavailable: %d)",
               unknown, ref_na);
      test_skip("opt_tuav_opt", det);
   } else {
      snprintf(det, sizeof(det), "%d optional formats with UAV_TYPED_LOAD compared, bit tables printed", compared);
      test_pass("opt_tuav_opt", det);
   }
}

/* ---- 多视口与分层渲染 -------------------------------------------------------------------------------- */

/* 渲染目标统一用 R8G8B8A8_UNORM、单 mip、单采样。每个实例的颜色由实例号算出来，CPU 期望图用同一条
 * 算式，因此"两边都没画"不会被当成通过；颜色码都离清屏色很远，按容差 1 比也不会混淆。 */
#define OPT_VP_W 128u /* opt_vp16：4×4 个 32×32 的格子 */
#define OPT_VP_H 128u
#define OPT_VP_CELL 32u
#define OPT_VP_COUNT 16u

#define OPT_LAYER_W 64u /* opt_vprt_*：4×4 个 16×16 的格子，16 层 */
#define OPT_LAYER_H 64u
#define OPT_LAYER_CELL 16u
#define OPT_LAYER_COUNT 16u

#define OPT_RT_W 16u /* opt_rtidx_*：整层铺满一种颜色 */
#define OPT_RT_H 16u
#define OPT_RT_BYTES (OPT_RT_W * OPT_RT_H * 4u)
#define OPT_IR_RT_W 64u
#define OPT_IR_RT_H 64u
#define OPT_IR_RT_BYTES (OPT_IR_RT_W * OPT_IR_RT_H * 4u)
#define OPT_IR_TRIANGLES_PER_LAYER 30000u

/* 实例号或层号对应的颜色码。R/G/B 都在 16～223，互不相同，清屏黑与它按容差 1 比也不会混。 */
static unsigned
opt_color_code(unsigned id, unsigned ch)
{
   if (ch == 0u) {
      return 16u + (id * 37u) % 200u;
   }
   if (ch == 1u) {
      return 32u + (id * 83u) % 190u;
   }
   if (ch == 2u) {
      return 64u + (id * 29u) % 160u;
   }
   return 255u;
}

#define OPT_HLSL_COLOR                                                                                            \
   "float4 opt_color(uint i) {\n"                                                                                 \
   "  return float4((float)(16u + ((i * 37u) % 200u)) / 255.0,\n"                                                 \
   "                (float)(32u + ((i * 83u) % 190u)) / 255.0,\n"                                                 \
   "                (float)(64u + ((i * 29u) % 160u)) / 255.0, 1.0);\n"                                            \
   "}\n"

/* 全屏三角由顶点号生成；实例号从 SV_InstanceID 传下去，几何或域着色器据此写下标与颜色。 */
#define OPT_HLSL_VS                                                                                               \
   "struct O { float4 pos : SV_Position; uint iid : TEXCOORD0; };\n"                                               \
   "O opt_vs(uint vid : SV_VertexID, uint iid : SV_InstanceID) {\n"                                                \
   "  float2 v = float2(vid == 1u ? 3.0f : -1.0f, vid == 2u ? 3.0f : -1.0f);\n"                                    \
   "  O o;\n"                                                                                                     \
   "  o.pos = float4(v, 0.0f, 1.0f);\n"                                                                            \
   "  o.iid = iid;\n"                                                                                             \
   "  return o;\n"                                                                                                \
   "}\n"

/* 几何着色器按实例号写 SV_ViewportArrayIndex。 */
#define OPT_HLSL_GS_VP                                                                                            \
   "struct GI { float4 pos : SV_Position; uint iid : TEXCOORD0; };\n"                                             \
   "struct GO { float4 pos : SV_Position; float4 col : COLOR0; uint vp : SV_ViewportArrayIndex; };\n"             \
   "[maxvertexcount(3)]\n"                                                                                        \
   "void opt_gs_vp(triangle GI i[3], inout TriangleStream<GO> s) {\n"                                             \
   "  GO o;\n"                                                                                                    \
   "  o.col = opt_color(i[0].iid);\n"                                                                             \
   "  o.vp = i[0].iid;\n"                                                                                        \
   "  o.pos = i[0].pos; s.Append(o);\n"                                                                         \
   "  o.pos = i[1].pos; s.Append(o);\n"                                                                         \
   "  o.pos = i[2].pos; s.Append(o);\n"                                                                         \
   "  s.RestartStrip();\n"                                                                                        \
   "}\n"

/* 几何着色器按实例号写 SV_RenderTargetArrayIndex。 */
#define OPT_HLSL_GS_RT                                                                                            \
   "struct GI { float4 pos : SV_Position; uint iid : TEXCOORD0; };\n"                                             \
   "struct GO { float4 pos : SV_Position; float4 col : COLOR0; uint rt : SV_RenderTargetArrayIndex; };\n"         \
   "[maxvertexcount(3)]\n"                                                                                        \
   "void opt_gs_rt(triangle GI i[3], inout TriangleStream<GO> s) {\n"                                             \
   "  GO o;\n"                                                                                                    \
   "  o.col = opt_color(i[0].iid);\n"                                                                             \
   "  o.rt = i[0].iid;\n"                                                                                        \
   "  o.pos = i[0].pos; s.Append(o);\n"                                                                         \
   "  o.pos = i[1].pos; s.Append(o);\n"                                                                         \
   "  o.pos = i[2].pos; s.Append(o);\n"                                                                         \
   "  s.RestartStrip();\n"                                                                                        \
   "}\n"

/* 视口下标越界的那一遍：第二个绘制里固定写 16，按 D3D 规则应落到第 0 个视口。SV_InstanceID
 * 每次都从 0 起，不能用 StartInstanceLocation 让实例号等于 16。 */
#define OPT_HLSL_GS_VP16                                                                                          \
   "struct GI { float4 pos : SV_Position; uint iid : TEXCOORD0; };\n"                                             \
   "struct GO { float4 pos : SV_Position; float4 col : COLOR0; uint vp : SV_ViewportArrayIndex; };\n"             \
   "[maxvertexcount(3)]\n"                                                                                        \
   "void opt_gs_vp16(triangle GI i[3], inout TriangleStream<GO> s) {\n"                                          \
   "  GO o;\n"                                                                                                    \
   "  o.col = opt_color(16u);\n"                                                                                 \
   "  o.vp = 16u;\n"                                                                                             \
   "  o.pos = i[0].pos; s.Append(o);\n"                                                                         \
   "  o.pos = i[1].pos; s.Append(o);\n"                                                                         \
   "  o.pos = i[2].pos; s.Append(o);\n"                                                                         \
   "  s.RestartStrip();\n"                                                                                        \
   "}\n"

/* 256 层的用例只画首尾两层：两个实例按实例号分别写第 0 与第 255 层。 */
#define OPT_HLSL_GS_RT_FIRST_LAST                                                                                 \
   "struct GI { float4 pos : SV_Position; uint iid : TEXCOORD0; };\n"                                             \
   "struct GO { float4 pos : SV_Position; float4 col : COLOR0; uint rt : SV_RenderTargetArrayIndex; };\n"         \
   "[maxvertexcount(3)]\n"                                                                                        \
   "void opt_gs_rt_first_last(triangle GI i[3], inout TriangleStream<GO> s) {\n"                                  \
   "  GO o;\n"                                                                                                    \
   "  uint rt = i[0].iid == 0u ? 0u : 255u;\n"                                                                   \
   "  o.col = opt_color(rt);\n"                                                                                   \
   "  o.rt = rt;\n"                                                                                               \
   "  o.pos = i[0].pos; s.Append(o);\n"                                                                         \
   "  o.pos = i[1].pos; s.Append(o);\n"                                                                         \
   "  o.pos = i[2].pos; s.Append(o);\n"                                                                         \
   "  s.RestartStrip();\n"                                                                                        \
   "}\n"

/* 增量渲染压力批：每层至少 30000 个三角形，实例号按固定批大小映射到层号。 */
#define OPT_HLSL_GS_RT_IR                                                                                          \
   "struct GI { float4 pos : SV_Position; uint iid : TEXCOORD0; };\n"                                             \
   "struct GO { float4 pos : SV_Position; float4 col : COLOR0; uint rt : SV_RenderTargetArrayIndex; };\n"         \
   "[maxvertexcount(3)]\n"                                                                                        \
   "void opt_gs_rt_ir(triangle GI i[3], inout TriangleStream<GO> s) {\n"                                        \
   "  uint rt = i[0].iid / 30000u;\n"                                                                              \
   "  GO o;\n"                                                                                                    \
   "  o.col = opt_color(rt);\n"                                                                                   \
   "  o.rt = rt;\n"                                                                                                \
   "  o.pos = i[0].pos; s.Append(o);\n"                                                                            \
   "  o.pos = i[1].pos; s.Append(o);\n"                                                                            \
   "  o.pos = i[2].pos; s.Append(o);\n"                                                                            \
   "  s.RestartStrip();\n"                                                                                        \
   "}\n"

/* 顶点着色器同时写两个下标。11_1 的能力位为真时才允许这样写。层号取实例号，视口号取
 * 15 减实例号：两个下标写成同一个值、互换或只写一个时，逐层的格子位置都对不上期望图。 */
#define OPT_HLSL_VS_BOTH                                                                                          \
   "struct O { float4 pos : SV_Position; float4 col : COLOR0; uint vp : SV_ViewportArrayIndex;"                   \
   " uint rt : SV_RenderTargetArrayIndex; };\n"                                                                   \
   "O opt_vs_both(uint vid : SV_VertexID, uint iid : SV_InstanceID) {\n"                                          \
   "  float2 v = float2(vid == 1u ? 3.0f : -1.0f, vid == 2u ? 3.0f : -1.0f);\n"                                 \
   "  O o;\n"                                                                                                     \
   "  o.pos = float4(v, 0.0f, 1.0f);\n"                                                                           \
   "  o.col = opt_color(iid);\n"                                                                                  \
   "  o.vp = 15u - iid;\n"                                                                                        \
   "  o.rt = iid;\n"                                                                                              \
   "  return o;\n"                                                                                                \
   "}\n"

/* 像素着色器只把顶点或几何阶段传下来的颜色写出去。 */
#define OPT_HLSL_PS                                                                                               \
   "float4 opt_ps(float4 p : SV_Position, float4 col : COLOR0) : SV_Target { return col; }\n"

/* 曲面细分：顶点、外壳、域三段。域着色器同时写两个下标。外壳只把三个控制点原样传下去。 */
#define OPT_HLSL_TESS_VS                                                                                          \
   "struct O { float3 pos : POSITION; uint iid : TEXCOORD0; };\n"                                                 \
   "O opt_tess_vs(uint vid : SV_VertexID, uint iid : SV_InstanceID) {\n"                                          \
   "  float2 v = float2(vid == 1u ? 3.0f : -1.0f, vid == 2u ? 3.0f : -1.0f);\n"                                 \
   "  O o;\n"                                                                                                     \
   "  o.pos = float3(v, 0.0f);\n"                                                                                 \
   "  o.iid = iid;\n"                                                                                             \
   "  return o;\n"                                                                                                \
   "}\n"

#define OPT_HLSL_HS                                                                                               \
   "struct HI { float3 pos : POSITION; uint iid : TEXCOORD0; };\n"                                                \
   "struct HP { float edges[3] : SV_TessFactor; float inside : SV_InsideTessFactor; };\n"                          \
   "[domain(\"tri\")]\n"                                                                                          \
   "[partitioning(\"integer\")]\n"                                                                                \
   "[outputtopology(\"triangle_cw\")]\n"                                                                          \
   "[outputcontrolpoints(3)]\n"                                                                                   \
   "[patchconstantfunc(\"opt_hs_patch\")]\n"                                                                      \
   "HI opt_hs(InputPatch<HI, 3> p, uint i : SV_OutputControlPointID) { return p[i]; }\n"                          \
   "HP opt_hs_patch(InputPatch<HI, 3> p) {\n"                                                                     \
   "  HP o;\n"                                                                                                    \
   "  o.edges[0] = 1.0f; o.edges[1] = 1.0f; o.edges[2] = 1.0f; o.inside = 1.0f;\n"                                \
   "  return o;\n"                                                                                                \
   "}\n"

#define OPT_HLSL_DS                                                                                               \
   "struct HO { float3 pos : POSITION; uint iid : TEXCOORD0; };\n"                                                \
   "struct HP { float edges[3] : SV_TessFactor; float inside : SV_InsideTessFactor; };\n"                          \
   "struct DO { float4 pos : SV_Position; float4 col : COLOR0; uint vp : SV_ViewportArrayIndex;"                   \
   " uint rt : SV_RenderTargetArrayIndex; };\n"                                                                   \
   "[domain(\"tri\")]\n"                                                                                          \
   "DO opt_ds(HP pc, float3 dl : SV_DomainLocation, const OutputPatch<HO, 3> p) {\n"                              \
   "  DO o;\n"                                                                                                    \
   "  o.pos = float4(p[0].pos * dl.x + p[1].pos * dl.y + p[2].pos * dl.z, 1.0f);\n"                               \
   "  o.col = opt_color(p[0].iid);\n"                                                                             \
   "  o.vp = 15u - p[0].iid;\n"                                                                                   \
   "  o.rt = p[0].iid;\n"                                                                                         \
   "  return o;\n"                                                                                                \
   "}\n"

/* 一次绘制：同一个几何/顶点着色器画 instances 个实例。start 是 StartInstanceLocation，只影响按
 * 实例读取顶点缓冲，不改变 SV_InstanceID；本文件的绘制都用 0。 */
typedef struct {
   unsigned instances;
   unsigned start;
} opt_draw_t;

/* 一次绘制作业：资源形状、视口与裁剪框、着色器字节码、要读回的层。着色器字节码由调用方编译，
 * 这里只按设备建对象。某个阶段为 NULL 表示不绑该阶段。 */
typedef struct {
   ID3DBlob *vs, *gs, *hs, *ds, *ps;
   /* 第二个绘制阶段可换一份几何着色器（视口下标越界的那一遍固定写 16）；为空时不换。 */
   ID3DBlob *gs2;
   const D3D11_VIEWPORT *vp;
   unsigned nvp;
   const D3D11_RECT *sc;
   unsigned nsc;
   int scissor;
   D3D11_PRIMITIVE_TOPOLOGY topo;
   unsigned w, h, layers;
   int cube;
   const opt_draw_t *draws;
   unsigned ndraws;
   const opt_draw_t *draws2;
   unsigned ndraws2;
   const unsigned *read; /* 要读回的层号；每层 w*h*4 字节，按这个次序排 */
   unsigned nread;
   uint8_t *out; /* 调用方分配，nread*w*h*4 字节 */
   /* 增量渲染压力项的阶段名。非空时不符层额外输出像素分布；其它子测试由 memset 置空。 */
   const char *diag_phase;
} opt_draw_job_t;

/* 建二维数组纹理；cube 为真时按立方纹理建，layers 为 6。 */
static ID3D11Texture2D *
opt_mk_array(pdev_t *d, unsigned w, unsigned h, unsigned layers, int cube, HRESULT *err)
{
   D3D11_TEXTURE2D_DESC td;
   memset(&td, 0, sizeof(td));
   td.Width = w;
   td.Height = h;
   td.MipLevels = 1;
   td.ArraySize = layers;
   td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = D3D11_BIND_RENDER_TARGET;
   td.MiscFlags = cube ? D3D11_RESOURCE_MISC_TEXTURECUBE : 0;
   ID3D11Texture2D *tex = NULL;
   *err = d->dev->lpVtbl->CreateTexture2D(d->dev, &td, NULL, &tex);
   if (FAILED(*err)) {
      return NULL;
   }
   return tex;
}

/* 整组的渲染目标视图：二维数组覆盖全部层。立方纹理也用二维数组视图（ArraySize 为 6），
 * 几何着色器写的层号就是面号；D3D11 没有立方类型的渲染目标视图。 */
static ID3D11RenderTargetView *
opt_mk_rtv(pdev_t *d, ID3D11Texture2D *tex, unsigned layers, HRESULT *err)
{
   D3D11_RENDER_TARGET_VIEW_DESC rd;
   memset(&rd, 0, sizeof(rd));
   rd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
   rd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DARRAY;
   rd.Texture2DArray.MipSlice = 0;
   rd.Texture2DArray.FirstArraySlice = 0;
   rd.Texture2DArray.ArraySize = layers;
   ID3D11RenderTargetView *rtv = NULL;
   *err = d->dev->lpVtbl->CreateRenderTargetView(d->dev, (ID3D11Resource *)tex, &rd, &rtv);
   if (FAILED(*err)) {
      return NULL;
   }
   return rtv;
}

/* 逐个层读回。立方纹理与二维数组都按子资源号复制到单层的 STAGING 纹理，因此只读要判的层，
 * 256 层的用例不必整份 4 MiB 读回。 */
static int
opt_read_layers(pdev_t *d, ID3D11Texture2D *src, const unsigned *which, unsigned nw, uint8_t *dst, HRESULT *err)
{
   D3D11_TEXTURE2D_DESC sd, td;
   src->lpVtbl->GetDesc(src, &sd);
   td = sd;
   td.ArraySize = 1;
   td.Usage = D3D11_USAGE_STAGING;
   td.BindFlags = 0;
   td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
   td.MiscFlags = 0;
   ID3D11Texture2D *stg = NULL;
   *err = d->dev->lpVtbl->CreateTexture2D(d->dev, &td, NULL, &stg);
   if (FAILED(*err) || !stg) {
      return 0;
   }
   const SIZE_T row = (SIZE_T)sd.Width * 4u;
   for (unsigned k = 0; k < nw; k++) {
      d->ctx->lpVtbl->CopySubresourceRegion(d->ctx, (ID3D11Resource *)stg, 0, 0, 0, 0,
                                            (ID3D11Resource *)src, which[k], NULL);
      D3D11_MAPPED_SUBRESOURCE m;
      *err = d->ctx->lpVtbl->Map(d->ctx, (ID3D11Resource *)stg, 0, D3D11_MAP_READ, 0, &m);
      if (FAILED(*err)) {
         stg->lpVtbl->Release(stg);
         return 0;
      }
      uint8_t *out = dst + (SIZE_T)k * row * sd.Height;
      for (UINT y = 0; y < sd.Height; y++) {
         memcpy(out + (SIZE_T)y * row, (const uint8_t *)m.pData + (SIZE_T)y * m.RowPitch, row);
      }
      d->ctx->lpVtbl->Unmap(d->ctx, (ID3D11Resource *)stg, 0);
   }
   stg->lpVtbl->Release(stg);
   return 1;
}

/* 一边建资源、清屏、绑状态、按 draw 列表绘制，最后读回要判的层。 */
static int
opt_draw_side(pdev_t *d, const opt_draw_job_t *j, HRESULT *err, const char **stage)
{
   ID3D11Texture2D *tex = NULL;
   ID3D11RenderTargetView *rtv = NULL;
   ID3D11VertexShader *vs = NULL;
   ID3D11GeometryShader *gs = NULL;
   ID3D11GeometryShader *gs2 = NULL;
   ID3D11HullShader *hs = NULL;
   ID3D11DomainShader *ds = NULL;
   ID3D11PixelShader *ps = NULL;
   ID3D11RasterizerState *rs = NULL;
   const float black[4] = { 0.0f, 0.0f, 0.0f, 1.0f };

   *stage = "CreateTexture2D";
   tex = opt_mk_array(d, j->w, j->h, j->layers, j->cube, err);
   if (!tex) {
      goto fail;
   }
   *stage = "CreateRenderTargetView";
   rtv = opt_mk_rtv(d, tex, j->layers, err);
   if (!rtv) {
      goto fail;
   }

   *stage = "CreateVertexShader";
   if (j->vs) {
      *err = d->dev->lpVtbl->CreateVertexShader(d->dev, j->vs->lpVtbl->GetBufferPointer(j->vs),
                                                j->vs->lpVtbl->GetBufferSize(j->vs), NULL, &vs);
      if (FAILED(*err) || !vs) {
         goto fail;
      }
   }
   *stage = "CreateGeometryShader";
   if (j->gs) {
      *err = d->dev->lpVtbl->CreateGeometryShader(d->dev, j->gs->lpVtbl->GetBufferPointer(j->gs),
                                                  j->gs->lpVtbl->GetBufferSize(j->gs), NULL, &gs);
      if (FAILED(*err) || !gs) {
         goto fail;
      }
   }
   *stage = "CreateGeometryShader(second)";
   if (j->gs2) {
      *err = d->dev->lpVtbl->CreateGeometryShader(d->dev, j->gs2->lpVtbl->GetBufferPointer(j->gs2),
                                                  j->gs2->lpVtbl->GetBufferSize(j->gs2), NULL, &gs2);
      if (FAILED(*err) || !gs2) {
         goto fail;
      }
   }
   *stage = "CreateHullShader";
   if (j->hs) {
      *err = d->dev->lpVtbl->CreateHullShader(d->dev, j->hs->lpVtbl->GetBufferPointer(j->hs),
                                              j->hs->lpVtbl->GetBufferSize(j->hs), NULL, &hs);
      if (FAILED(*err) || !hs) {
         goto fail;
      }
   }
   *stage = "CreateDomainShader";
   if (j->ds) {
      *err = d->dev->lpVtbl->CreateDomainShader(d->dev, j->ds->lpVtbl->GetBufferPointer(j->ds),
                                                j->ds->lpVtbl->GetBufferSize(j->ds), NULL, &ds);
      if (FAILED(*err) || !ds) {
         goto fail;
      }
   }
   *stage = "CreatePixelShader";
   if (j->ps) {
      *err = d->dev->lpVtbl->CreatePixelShader(d->dev, j->ps->lpVtbl->GetBufferPointer(j->ps),
                                               j->ps->lpVtbl->GetBufferSize(j->ps), NULL, &ps);
      if (FAILED(*err) || !ps) {
         goto fail;
      }
   }

   *stage = "CreateRasterizerState";
   D3D11_RASTERIZER_DESC rd;
   memset(&rd, 0, sizeof(rd));
   rd.FillMode = D3D11_FILL_SOLID;
   rd.CullMode = D3D11_CULL_NONE;
   rd.DepthClipEnable = TRUE;
   rd.ScissorEnable = j->scissor ? TRUE : FALSE;
   *err = d->dev->lpVtbl->CreateRasterizerState(d->dev, &rd, &rs);
   if (FAILED(*err) || !rs) {
      goto fail;
   }

   *stage = "Draw";
   d->ctx->lpVtbl->RSSetState(d->ctx, rs);
   if (j->scissor) {
      d->ctx->lpVtbl->RSSetScissorRects(d->ctx, j->nsc, j->sc);
   }
   d->ctx->lpVtbl->RSSetViewports(d->ctx, j->nvp, j->vp);
   d->ctx->lpVtbl->OMSetRenderTargets(d->ctx, 1, &rtv, NULL);
   d->ctx->lpVtbl->ClearRenderTargetView(d->ctx, rtv, black);
   d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, j->topo);
   d->ctx->lpVtbl->VSSetShader(d->ctx, vs, NULL, 0);
   d->ctx->lpVtbl->GSSetShader(d->ctx, gs, NULL, 0);
   d->ctx->lpVtbl->HSSetShader(d->ctx, hs, NULL, 0);
   d->ctx->lpVtbl->DSSetShader(d->ctx, ds, NULL, 0);
   d->ctx->lpVtbl->PSSetShader(d->ctx, ps, NULL, 0);
   for (unsigned k = 0; k < j->ndraws; k++) {
      d->ctx->lpVtbl->DrawInstanced(d->ctx, 3u, j->draws[k].instances, 0, j->draws[k].start);
   }
   /* 第二个绘制阶段换一份几何着色器，用于视口下标越界的那一遍。 */
   if (j->gs2) {
      d->ctx->lpVtbl->GSSetShader(d->ctx, gs2, NULL, 0);
      for (unsigned k = 0; k < j->ndraws2; k++) {
         d->ctx->lpVtbl->DrawInstanced(d->ctx, 3u, j->draws2[k].instances, 0, j->draws2[k].start);
      }
   }
   /* 解绑，下面的读回不让上一次的渲染目标与着色器继续挂着 */
   d->ctx->lpVtbl->OMSetRenderTargets(d->ctx, 0, NULL, NULL);
   d->ctx->lpVtbl->VSSetShader(d->ctx, NULL, NULL, 0);
   d->ctx->lpVtbl->GSSetShader(d->ctx, NULL, NULL, 0);
   d->ctx->lpVtbl->HSSetShader(d->ctx, NULL, NULL, 0);
   d->ctx->lpVtbl->DSSetShader(d->ctx, NULL, NULL, 0);
   d->ctx->lpVtbl->PSSetShader(d->ctx, NULL, NULL, 0);
   d->ctx->lpVtbl->RSSetState(d->ctx, NULL);

   *stage = "readback";
   if (!opt_read_layers(d, tex, j->read, j->nread, j->out, err)) {
      goto fail;
   }

   rs->lpVtbl->Release(rs);
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (ds) {
      ds->lpVtbl->Release(ds);
   }
   if (hs) {
      hs->lpVtbl->Release(hs);
   }
   if (gs) {
      gs->lpVtbl->Release(gs);
   }
   if (gs2) {
      gs2->lpVtbl->Release(gs2);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   rtv->lpVtbl->Release(rtv);
   tex->lpVtbl->Release(tex);
   return 1;

fail:
   if (rs) {
      rs->lpVtbl->Release(rs);
   }
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (ds) {
      ds->lpVtbl->Release(ds);
   }
   if (hs) {
      hs->lpVtbl->Release(hs);
   }
   if (gs) {
      gs->lpVtbl->Release(gs);
   }
   if (gs2) {
      gs2->lpVtbl->Release(gs2);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (rtv) {
      rtv->lpVtbl->Release(rtv);
   }
   if (tex) {
      tex->lpVtbl->Release(tex);
   }
   return 0;
}

/* 输出一层不符像素的分布：不符像素数、四角与中心的实际 RGBA、整层精确颜色直方图的前三项。
 * 颜色按 R | G<<8 | B<<16 | A<<24 排序，与主机字节序无关；位置在排序前从原图取得。 */
static void
opt_diag_layer(const char *name, const char *phase, unsigned layer, unsigned w, unsigned h,
               const uint8_t *dut, const uint8_t *other, const char *other_name)
{
   const unsigned pixels = w * h;
   uint32_t colors[4096];
   uint32_t best_color[3] = { 0, 0, 0 };
   unsigned best_count[3] = { 0, 0, 0 };
   unsigned bad = 0;
   const uint8_t *tl = dut;
   const uint8_t *tr = dut + (SIZE_T)(w - 1u) * 4u;
   const uint8_t *bl = dut + (SIZE_T)(h - 1u) * w * 4u;
   const uint8_t *br = bl + (SIZE_T)(w - 1u) * 4u;
   const uint8_t *ctr = dut + ((SIZE_T)(h / 2u) * w + w / 2u) * 4u;

   if (pixels > sizeof(colors) / sizeof(colors[0])) {
      printf("    %s %s: layer %u too large for diagnostics (%ux%u)\n", name, phase, layer, w, h);
      return;
   }

   for (unsigned i = 0; i < pixels; i++) {
      const uint8_t *px = dut + (SIZE_T)i * 4u;
      const uint8_t *want = other + (SIZE_T)i * 4u;
      cmp_t r;
      cmp_bytes_tol(px, want, 4u, 1u, &r);
      if (!r.ok) {
         bad++;
      }
      colors[i] = (uint32_t)px[0] | ((uint32_t)px[1] << 8) | ((uint32_t)px[2] << 16) |
                  ((uint32_t)px[3] << 24);
   }
   qsort(colors, pixels, sizeof(colors[0]), u32_cmp);

   for (unsigned i = 0; i < pixels;) {
      unsigned j = i + 1u;
      while (j < pixels && colors[j] == colors[i]) {
         j++;
      }
      const unsigned count = j - i;
      for (unsigned k = 0; k < 3; k++) {
         if (count > best_count[k] || (count == best_count[k] && colors[i] < best_color[k])) {
            for (unsigned m = 2; m > k; m--) {
               best_count[m] = best_count[m - 1u];
               best_color[m] = best_color[m - 1u];
            }
            best_count[k] = count;
            best_color[k] = colors[i];
            break;
         }
      }
      i = j;
   }

   printf("    %s %s: layer %u vs %s: %u/%u pixels differ (tol 1); dut tl rgba 0x%02x 0x%02x 0x%02x 0x%02x"
          " tr 0x%02x 0x%02x 0x%02x 0x%02x bl 0x%02x 0x%02x 0x%02x 0x%02x"
          " br 0x%02x 0x%02x 0x%02x 0x%02x center 0x%02x 0x%02x 0x%02x 0x%02x; top",
          name, phase, layer, other_name, bad, pixels,
          tl[0], tl[1], tl[2], tl[3], tr[0], tr[1], tr[2], tr[3],
          bl[0], bl[1], bl[2], bl[3], br[0], br[1], br[2], br[3],
          ctr[0], ctr[1], ctr[2], ctr[3]);
   for (unsigned k = 0; k < 3 && best_count[k]; k++) {
      printf(" 0x%08x=%u", best_color[k], best_count[k]);
   }
   printf("\n");
}

/* 两边各运行同一个作业，先与 CPU 期望图比，再与参照侧比。返回 0 = 通过、1 = 不通过、2 = 跳过。
 * skip_ds_create 为真时，域或外壳着色器建不成按 SKIP 记（域着色器写下标的前提）。 */
static int
opt_run_pair(const char *name, pdev_t *dut, pdev_t *ref, opt_draw_job_t *j, const uint8_t *exp,
             int skip_ds_create, char *det, size_t detsz)
{
   const SIZE_T bytes = (SIZE_T)j->nread * j->w * j->h * 4u;
   uint8_t *dut_data = malloc(bytes);
   uint8_t *ref_data = malloc(bytes);
   HRESULT hr = S_OK;
   const char *stage = "?";
   int ok = 1, have_ref = 0;

   if (!dut_data || !ref_data) {
      free(dut_data);
      free(ref_data);
      snprintf(det, detsz, "malloc failed");
      return 1;
   }

   j->out = dut_data;
   g_step = "opt draw dut";
   if (!opt_draw_side(dut, j, &hr, &stage)) {
      if (skip_ds_create && (strstr(stage, "DomainShader") || strstr(stage, "HullShader"))) {
         snprintf(det, detsz, "dut %s failed hr=0x%08lx: domain shader not buildable", stage, (unsigned long)hr);
         free(dut_data);
         free(ref_data);
         return 2;
      }
      snprintf(det, detsz, "dut %s failed hr=0x%08lx", stage, (unsigned long)hr);
      free(dut_data);
      free(ref_data);
      return 1;
   }

   j->out = ref_data;
   g_step = "opt draw ref";
   if (!opt_draw_side(ref, j, &hr, &stage)) {
      printf("    NOTE: %s ref not run: %s failed hr=0x%08lx\n", name, stage, (unsigned long)hr);
      fflush(stdout);
   } else {
      have_ref = 1;
   }

   for (unsigned k = 0; k < j->nread; k++) {
      cmp_t r;
      cmp_tex_rows(dut_data + (SIZE_T)k * j->w * j->h * 4u, (SIZE_T)j->w * 4u,
                   exp + (SIZE_T)k * j->w * j->h * 4u, (SIZE_T)j->w * 4u, j->w, j->h, 1, &r);
      if (!r.ok) {
         snprintf(det, detsz, "layer %u vs expected pixel %zu: got 0x%02x want 0x%02x", j->read[k], r.pos / 4u, r.got,
                  r.want);
         ok = 0;
         break;
      }
   }
   if (!ok && j->diag_phase) {
      for (unsigned k = 0; k < j->nread; k++) {
         cmp_t r;
         cmp_tex_rows(dut_data + (SIZE_T)k * j->w * j->h * 4u, (SIZE_T)j->w * 4u,
                      exp + (SIZE_T)k * j->w * j->h * 4u, (SIZE_T)j->w * 4u, j->w, j->h, 1, &r);
         if (!r.ok) {
            opt_diag_layer(name, j->diag_phase, j->read[k], j->w, j->h,
                           dut_data + (SIZE_T)k * j->w * j->h * 4u,
                           exp + (SIZE_T)k * j->w * j->h * 4u, "expected");
         }
      }
   }
   if (ok && have_ref) {
      for (unsigned k = 0; k < j->nread; k++) {
         cmp_t r;
         cmp_tex_rows(dut_data + (SIZE_T)k * j->w * j->h * 4u, (SIZE_T)j->w * 4u,
                      ref_data + (SIZE_T)k * j->w * j->h * 4u, (SIZE_T)j->w * 4u, j->w, j->h, 1, &r);
         if (!r.ok) {
            snprintf(det, detsz, "layer %u vs ref pixel %zu: got 0x%02x want 0x%02x", j->read[k], r.pos / 4u, r.got,
                     r.want);
            ok = 0;
            break;
         }
      }
      if (!ok && j->diag_phase) {
         for (unsigned k = 0; k < j->nread; k++) {
            cmp_t r;
            cmp_tex_rows(dut_data + (SIZE_T)k * j->w * j->h * 4u, (SIZE_T)j->w * 4u,
                         ref_data + (SIZE_T)k * j->w * j->h * 4u, (SIZE_T)j->w * 4u, j->w, j->h, 1, &r);
            if (!r.ok) {
               opt_diag_layer(name, j->diag_phase, j->read[k], j->w, j->h,
                              dut_data + (SIZE_T)k * j->w * j->h * 4u,
                              ref_data + (SIZE_T)k * j->w * j->h * 4u, "ref");
            }
         }
      }
   }
   j->out = NULL;
   free(dut_data);
   free(ref_data);
   return ok ? 0 : 1;
}

/* 期望图的公共部分：清成不透明黑，再把矩形内的像素涂成实例号的颜色。 */
static void
opt_clear_pixels(uint8_t *p, unsigned pixels)
{
   for (unsigned i = 0; i < pixels; i++) {
      p[i * 4u + 0u] = 0;
      p[i * 4u + 1u] = 0;
      p[i * 4u + 2u] = 0;
      p[i * 4u + 3u] = 255u;
   }
}

static void
opt_paint(uint8_t *p, unsigned w, unsigned h, unsigned x0, unsigned y0, unsigned x1, unsigned y1, unsigned id)
{
   for (unsigned y = y0; y < y1 && y < h; y++) {
      for (unsigned x = x0; x < x1 && x < w; x++) {
         uint8_t *px = p + ((SIZE_T)y * w + x) * 4u;
         px[0] = (uint8_t)opt_color_code(id, 0u);
         px[1] = (uint8_t)opt_color_code(id, 1u);
         px[2] = (uint8_t)opt_color_code(id, 2u);
         px[3] = (uint8_t)opt_color_code(id, 3u);
      }
   }
}

/* opt_vp16 的 16 组视口与裁剪框：每个占一个 32×32 的格子，位置、宽高、缩进都不同；
 * 裁剪框缩进后完全落在视口内，因此涂色区域就是裁剪框。 */
static void
opt_vp16_state(D3D11_VIEWPORT vp[OPT_VP_COUNT], D3D11_RECT sc[OPT_VP_COUNT])
{
   for (unsigned i = 0; i < OPT_VP_COUNT; i++) {
      const unsigned col = i % 4u, row = i / 4u;
      const unsigned x = col * OPT_VP_CELL + 1u + (i % 3u);
      const unsigned y = row * OPT_VP_CELL + 1u + ((i / 3u) % 3u);
      const unsigned w = 28u - (i % 2u);
      const unsigned hh = 28u - ((i / 2u) % 2u);
      vp[i].TopLeftX = (float)x;
      vp[i].TopLeftY = (float)y;
      vp[i].Width = (float)w;
      vp[i].Height = (float)hh;
      vp[i].MinDepth = 0.0f;
      vp[i].MaxDepth = 1.0f;
      sc[i].left = (LONG)(x + 1u + (i % 2u));
      sc[i].top = (LONG)(y + 1u + ((i / 2u) % 2u));
      sc[i].right = (LONG)(x + w - 1u);
      sc[i].bottom = (LONG)(y + hh - 1u);
   }
}

/* opt_vprt_* 的 16 组视口：4×4 个 64×64 目标里的 16×16 格子，按格子位置区分。 */
static void
opt_layer_viewports(D3D11_VIEWPORT vp[OPT_LAYER_COUNT])
{
   for (unsigned i = 0; i < OPT_LAYER_COUNT; i++) {
      const unsigned col = i % 4u, row = i / 4u;
      vp[i].TopLeftX = (float)(col * OPT_LAYER_CELL + 1u + (i % 2u));
      vp[i].TopLeftY = (float)(row * OPT_LAYER_CELL + 1u + ((i / 2u) % 2u));
      vp[i].Width = 12.0f;
      vp[i].Height = 12.0f;
      vp[i].MinDepth = 0.0f;
      vp[i].MaxDepth = 1.0f;
   }
}

/* 16 个视口与裁剪框各不相同一项的期望图：按实例号依次涂 0～15 的裁剪框，越界的第 16 个实例
 * 按 D3D 规则落到第 0 个视口与裁剪框，最后涂上它的颜色。 */
static void
opt_vp16_expected(uint8_t *p)
{
   D3D11_VIEWPORT vp[OPT_VP_COUNT];
   D3D11_RECT sc[OPT_VP_COUNT];
   opt_vp16_state(vp, sc);
   opt_clear_pixels(p, OPT_VP_W * OPT_VP_H);
   for (unsigned i = 0; i <= OPT_VP_COUNT; i++) {
      const unsigned k = i < OPT_VP_COUNT ? i : 0u;
      const unsigned x0 = (unsigned)sc[k].left;
      const unsigned y0 = (unsigned)sc[k].top;
      const unsigned x1 = (unsigned)sc[k].right;
      const unsigned y1 = (unsigned)sc[k].bottom;
      opt_paint(p, OPT_VP_W, OPT_VP_H, x0, y0, x1, y1, i);
   }
}

/* 分层绘制的期望图：实例 l 写第 l 层与第 15−l 个视口，所以第 l 层只涂第 15−l 个格子。 */
static void
opt_layer_expected(uint8_t *p, unsigned layers, const D3D11_VIEWPORT *vp)
{
   const unsigned px = OPT_LAYER_W * OPT_LAYER_H;
   for (unsigned l = 0; l < layers; l++) {
      uint8_t *layer = p + (SIZE_T)l * px * 4u;
      const unsigned vpi = layers - 1u - l;
      opt_clear_pixels(layer, px);
      opt_paint(layer, OPT_LAYER_W, OPT_LAYER_H, (unsigned)vp[vpi].TopLeftX, (unsigned)vp[vpi].TopLeftY,
                (unsigned)(vp[vpi].TopLeftX + vp[vpi].Width),
                (unsigned)(vp[vpi].TopLeftY + vp[vpi].Height), l);
   }
}

/* opt_vp16：16 个视口与 16 个裁剪框各不相同，几何着色器按实例号写视口号；第 16 个实例写越界值
 * 16，按 D3D 规则落到第 0 个视口。 */
static void
t_opt_vp16(pdev_t *dut, pdev_t *ref)
{
   ID3DBlob *vs = NULL, *gs = NULL, *gs2 = NULL, *ps = NULL;
   D3D11_VIEWPORT vp[OPT_VP_COUNT];
   D3D11_RECT sc[OPT_VP_COUNT];
   static const unsigned read0[1] = { 0u };
   static const opt_draw_t draws[1] = { { OPT_VP_COUNT, 0u } };
   static const opt_draw_t draws2[1] = { { 1u, 0u } };
   opt_draw_job_t j;
   uint8_t *exp = NULL;
   char det[320] = "";
   int run;

   g_step = "opt_vp16 compile";
   vs = compile_hlsl(OPT_HLSL_COLOR OPT_HLSL_VS, "opt_vs", "vs_5_0");
   gs = compile_hlsl(OPT_HLSL_COLOR OPT_HLSL_GS_VP, "opt_gs_vp", "gs_5_0");
   gs2 = compile_hlsl(OPT_HLSL_COLOR OPT_HLSL_GS_VP16, "opt_gs_vp16", "gs_5_0");
   ps = compile_hlsl(OPT_HLSL_PS, "opt_ps", "ps_5_0");
   if (!vs || !gs || !gs2 || !ps) {
      test_skip("opt_vp16", "no D3DCompile / shader compile failed, see line above");
      goto done;
   }

   opt_vp16_state(vp, sc);
   memset(&j, 0, sizeof(j));
   j.vs = vs;
   j.gs = gs;
   j.gs2 = gs2;
   j.ps = ps;
   j.vp = vp;
   j.nvp = OPT_VP_COUNT;
   j.sc = sc;
   j.nsc = OPT_VP_COUNT;
   j.scissor = 1;
   j.topo = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
   j.w = OPT_VP_W;
   j.h = OPT_VP_H;
   j.layers = 1;
   j.draws = draws;
   j.ndraws = 1;
   j.draws2 = draws2;
   j.ndraws2 = 1;
   j.read = read0;
   j.nread = 1;

   exp = malloc((SIZE_T)OPT_VP_W * OPT_VP_H * 4u);
   if (!exp) {
      test_fail("opt_vp16", "malloc failed");
      goto done;
   }
   opt_vp16_expected(exp);
   g_step = "opt_vp16 run";
   run = opt_run_pair("opt_vp16", dut, ref, &j, exp, 0, det, sizeof(det));
   if (run == 0) {
      test_pass("opt_vp16",
                "16 viewports/scissors, GS instance 16 out of range uses viewport 0, 65536 bytes match");
   } else if (run == 2) {
      test_skip("opt_vp16", det);
   } else {
      test_fail("opt_vp16", det);
   }
done:
   free(exp);
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (gs2) {
      gs2->lpVtbl->Release(gs2);
   }
   if (gs) {
      gs->lpVtbl->Release(gs);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
}

/* 分层绘制的公共部分：编译一份几何着色器，运行若干阶段，每个阶段给出层数、形状与要读回的层。 */
static void
t_opt_rtidx_gs(pdev_t *dut, pdev_t *ref)
{
   ID3DBlob *vs = NULL, *gs = NULL, *gs2 = NULL, *ps = NULL;
   static const D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)OPT_RT_W, (float)OPT_RT_H, 0.0f, 1.0f };
   static const unsigned read16[16] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };
   static const unsigned read256[3] = { 0u, 1u, 255u };
   static const opt_draw_t draws16[1] = { { 16u, 0u } };
   static const opt_draw_t draws256[1] = { { 2u, 0u } };
   opt_draw_job_t j;
   uint8_t *exp = NULL;
   char sub[320] = "";
   char det[320] = "";
   int run, ok = 1;

   g_step = "opt_rtidx_gs compile";
   vs = compile_hlsl(OPT_HLSL_COLOR OPT_HLSL_VS, "opt_vs", "vs_5_0");
   gs = compile_hlsl(OPT_HLSL_COLOR OPT_HLSL_GS_RT, "opt_gs_rt", "gs_5_0");
   gs2 = compile_hlsl(OPT_HLSL_COLOR OPT_HLSL_GS_RT_FIRST_LAST, "opt_gs_rt_first_last", "gs_5_0");
   ps = compile_hlsl(OPT_HLSL_PS, "opt_ps", "ps_5_0");
   if (!vs || !gs || !gs2 || !ps) {
      test_skip("opt_rtidx_gs", "no D3DCompile / shader compile failed, see line above");
      goto done;
   }

   memset(&j, 0, sizeof(j));
   j.vs = vs;
   j.gs = gs;
   j.ps = ps;
   j.vp = &vp;
   j.nvp = 1;
   j.topo = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
   j.w = OPT_RT_W;
   j.h = OPT_RT_H;

   /* 16 层：每层整幅涂上自己的颜色，逐层比。 */
   j.layers = 16u;
   j.draws = draws16;
   j.ndraws = 1;
   j.read = read16;
   j.nread = 16u;
   exp = malloc(16u * OPT_RT_BYTES);
   if (!exp) {
      test_fail("opt_rtidx_gs", "malloc failed");
      goto done;
   }
   for (unsigned l = 0; l < 16u; l++) {
      opt_clear_pixels(exp + (SIZE_T)l * OPT_RT_BYTES, OPT_RT_W * OPT_RT_H);
      opt_paint(exp + (SIZE_T)l * OPT_RT_BYTES, OPT_RT_W, OPT_RT_H, 0u, 0u, OPT_RT_W, OPT_RT_H, l);
   }
   j.diag_phase = "16 layers";
   g_step = "opt_rtidx_gs 16 layers";
   run = opt_run_pair("opt_rtidx_gs", dut, ref, &j, exp, 0, sub, sizeof(sub));
   if (run != 0) {
      snprintf(det, sizeof(det), "16 layers: %s", sub);
      ok = 0;
   }
   free(exp);
   exp = NULL;

   /* 256 层：只画第 0 与第 255 层，另读第 1 层确认其余层没有被顺带写。两个实例由第二份
    * 几何着色器按实例号分到首尾两层。 */
   j.layers = 256u;
   j.gs = gs2;
   j.draws = draws256;
   j.ndraws = 1;
   j.read = read256;
   j.nread = 3u;
   exp = malloc(3u * OPT_RT_BYTES);
   if (!exp) {
      test_fail("opt_rtidx_gs", "malloc failed");
      goto done;
   }
   opt_clear_pixels(exp, 3u * OPT_RT_W * OPT_RT_H);
   opt_paint(exp, OPT_RT_W, OPT_RT_H, 0u, 0u, OPT_RT_W, OPT_RT_H, 0u);
   opt_paint(exp + (SIZE_T)2u * OPT_RT_BYTES, OPT_RT_W, OPT_RT_H, 0u, 0u, OPT_RT_W, OPT_RT_H, 255u);
   j.diag_phase = "256 layers";
   g_step = "opt_rtidx_gs 256 layers";
   run = opt_run_pair("opt_rtidx_gs", dut, ref, &j, exp, 0, sub, sizeof(sub));
   if (run != 0 && ok) {
      snprintf(det, sizeof(det), "256 layers: %s", sub);
      ok = 0;
   }

   if (ok) {
      test_pass("opt_rtidx_gs", "16 layers and 256 layers (first/last) match per layer, tolerance 1");
   } else {
      test_fail("opt_rtidx_gs", det);
   }
done:
   free(exp);
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (gs2) {
      gs2->lpVtbl->Release(gs2);
   }
   if (gs) {
      gs->lpVtbl->Release(gs);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
}

/* 增量渲染压力批：先运行单层基线，再运行跨越第 8 层 tiler 描述符边界的 9 层批。 */
static void
t_opt_rtidx_ir(pdev_t *dut, pdev_t *ref)
{
   ID3DBlob *vs = NULL, *gs = NULL, *ps = NULL;
   static const D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)OPT_IR_RT_W, (float)OPT_IR_RT_H, 0.0f, 1.0f };
   static const unsigned read1[1] = { 0u };
   static const unsigned read9[9] = { 0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u };
   static const opt_draw_t draws1[1] = { { OPT_IR_TRIANGLES_PER_LAYER, 0u } };
   static const opt_draw_t draws9[1] = { { 9u * OPT_IR_TRIANGLES_PER_LAYER, 0u } };
   opt_draw_job_t j;
   uint8_t *exp = NULL;
   char sub[320] = "";
   char det[320] = "";
   int run, ok = 1;

   g_step = "opt_rtidx_ir compile";
   vs = compile_hlsl(OPT_HLSL_COLOR OPT_HLSL_VS, "opt_vs", "vs_5_0");
   gs = compile_hlsl(OPT_HLSL_COLOR OPT_HLSL_GS_RT_IR, "opt_gs_rt_ir", "gs_5_0");
   ps = compile_hlsl(OPT_HLSL_PS, "opt_ps", "ps_5_0");
   if (!vs || !gs || !ps) {
      test_skip("opt_rtidx_ir", "no D3DCompile / shader compile failed, see line above");
      goto done;
   }

   memset(&j, 0, sizeof(j));
   j.vs = vs;
   j.gs = gs;
   j.ps = ps;
   j.vp = &vp;
   j.nvp = 1;
   j.topo = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
   j.w = OPT_IR_RT_W;
   j.h = OPT_IR_RT_H;

   j.layers = 1u;
   j.draws = draws1;
   j.ndraws = 1;
   j.read = read1;
   j.nread = 1u;
   exp = malloc(OPT_IR_RT_BYTES);
   if (!exp) {
      test_fail("opt_rtidx_ir", "malloc failed");
      goto done;
   }
   opt_clear_pixels(exp, OPT_IR_RT_W * OPT_IR_RT_H);
   opt_paint(exp, OPT_IR_RT_W, OPT_IR_RT_H, 0u, 0u, OPT_IR_RT_W, OPT_IR_RT_H, 0u);
   j.diag_phase = "one layer";
   g_step = "opt_rtidx_ir one layer";
   run = opt_run_pair("opt_rtidx_ir", dut, ref, &j, exp, 0, sub, sizeof(sub));
   if (run != 0) {
      snprintf(det, sizeof(det), "one layer: %s", sub);
      ok = 0;
   }
   free(exp);
   exp = NULL;

   j.layers = 9u;
   j.draws = draws9;
   j.read = read9;
   j.nread = 9u;
   exp = malloc(9u * OPT_IR_RT_BYTES);
   if (!exp) {
      test_fail("opt_rtidx_ir", "malloc failed");
      goto done;
   }
   for (unsigned l = 0; l < 9u; l++) {
      opt_clear_pixels(exp + (SIZE_T)l * OPT_IR_RT_BYTES, OPT_IR_RT_W * OPT_IR_RT_H);
      opt_paint(exp + (SIZE_T)l * OPT_IR_RT_BYTES, OPT_IR_RT_W, OPT_IR_RT_H, 0u, 0u,
                OPT_IR_RT_W, OPT_IR_RT_H, l);
   }
   j.diag_phase = "nine layers";
   g_step = "opt_rtidx_ir nine layers";
   run = opt_run_pair("opt_rtidx_ir", dut, ref, &j, exp, 0, sub, sizeof(sub));
   if (run != 0 && ok) {
      snprintf(det, sizeof(det), "nine layers: %s", sub);
      ok = 0;
   }

   if (ok) {
      test_pass("opt_rtidx_ir",
                "one layer and 9-layer incremental-rendering stress batch, 30000 triangles per layer, tolerance 1");
   } else {
      test_fail("opt_rtidx_ir", det);
   }
done:
   free(exp);
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (gs) {
      gs->lpVtbl->Release(gs);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
}

/* 9 层二维数组与立方：几何着色器按实例号写 SV_RenderTargetArrayIndex。9 层跨过每 8 层一个
 * tiler 描述符的分界；立方验证面号按视图的层号解释。 */
static void
t_opt_rtidx_cube(pdev_t *dut, pdev_t *ref)
{
   ID3DBlob *vs = NULL, *gs = NULL, *ps = NULL;
   static const D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)OPT_RT_W, (float)OPT_RT_H, 0.0f, 1.0f };
   static const unsigned read9[9] = { 0, 1, 2, 3, 4, 5, 6, 7, 8 };
   static const unsigned read6[6] = { 0, 1, 2, 3, 4, 5 };
   static const opt_draw_t draws9[1] = { { 9u, 0u } };
   static const opt_draw_t draws6[1] = { { 6u, 0u } };
   opt_draw_job_t j;
   uint8_t *exp = NULL;
   char sub[320] = "";
   char det[320] = "";
   int run, ok = 1;

   g_step = "opt_rtidx_cube compile";
   vs = compile_hlsl(OPT_HLSL_COLOR OPT_HLSL_VS, "opt_vs", "vs_5_0");
   gs = compile_hlsl(OPT_HLSL_COLOR OPT_HLSL_GS_RT, "opt_gs_rt", "gs_5_0");
   ps = compile_hlsl(OPT_HLSL_PS, "opt_ps", "ps_5_0");
   if (!vs || !gs || !ps) {
      test_skip("opt_rtidx_cube", "no D3DCompile / shader compile failed, see line above");
      goto done;
   }

   memset(&j, 0, sizeof(j));
   j.vs = vs;
   j.gs = gs;
   j.ps = ps;
   j.vp = &vp;
   j.nvp = 1;
   j.topo = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
   j.w = OPT_RT_W;
   j.h = OPT_RT_H;

   /* 9 层二维数组。 */
   j.layers = 9u;
   j.draws = draws9;
   j.ndraws = 1;
   j.read = read9;
   j.nread = 9u;
   exp = malloc(9u * OPT_RT_BYTES);
   if (!exp) {
      test_fail("opt_rtidx_cube", "malloc failed");
      goto done;
   }
   for (unsigned l = 0; l < 9u; l++) {
      opt_clear_pixels(exp + (SIZE_T)l * OPT_RT_BYTES, OPT_RT_W * OPT_RT_H);
      opt_paint(exp + (SIZE_T)l * OPT_RT_BYTES, OPT_RT_W, OPT_RT_H, 0u, 0u, OPT_RT_W, OPT_RT_H, l);
   }
   j.diag_phase = "9 layers";
   g_step = "opt_rtidx_cube 9 layers";
   run = opt_run_pair("opt_rtidx_cube", dut, ref, &j, exp, 0, sub, sizeof(sub));
   if (run != 0) {
      snprintf(det, sizeof(det), "9 layers: %s", sub);
      ok = 0;
   }
   free(exp);
   exp = NULL;

   /* 立方六个面。 */
   j.layers = 6u;
   j.cube = 1;
   j.draws = draws6;
   j.ndraws = 1;
   j.read = read6;
   j.nread = 6u;
   exp = malloc(6u * OPT_RT_BYTES);
   if (!exp) {
      test_fail("opt_rtidx_cube", "malloc failed");
      goto done;
   }
   for (unsigned l = 0; l < 6u; l++) {
      opt_clear_pixels(exp + (SIZE_T)l * OPT_RT_BYTES, OPT_RT_W * OPT_RT_H);
      opt_paint(exp + (SIZE_T)l * OPT_RT_BYTES, OPT_RT_W, OPT_RT_H, 0u, 0u, OPT_RT_W, OPT_RT_H, l);
   }
   j.diag_phase = "cube";
   g_step = "opt_rtidx_cube cube";
   run = opt_run_pair("opt_rtidx_cube", dut, ref, &j, exp, 0, sub, sizeof(sub));
   if (run != 0 && ok) {
      snprintf(det, sizeof(det), "cube: %s", sub);
      ok = 0;
   }

   if (ok) {
      test_pass("opt_rtidx_cube", "9-layer array and 6-face cube match per layer, tolerance 1");
   } else {
      test_fail("opt_rtidx_cube", det);
   }
done:
   free(exp);
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (gs) {
      gs->lpVtbl->Release(gs);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
}

/* 查两侧 D3D11_OPTIONS3 的 VPAndRTArrayIndexFromAnyShaderFeedingRasterizer（顶点与域着色器能否写
 * 两个下标）。两侧都为 1 返回 1；否则返回 0，why 写原因，不打判据行。 */
static int
opt_vprt_cap_both(pdev_t *dut, pdev_t *ref, char *why, size_t whysz)
{
   D3D11_FEATURE_DATA_D3D11_OPTIONS3 od, orr;
   HRESULT hr;
   g_step = "opt_vprt OPTIONS3";
   hr = dut->dev->lpVtbl->CheckFeatureSupport(dut->dev, D3D11_FEATURE_D3D11_OPTIONS3, &od, (UINT)sizeof(od));
   if (FAILED(hr)) {
      snprintf(why, whysz, "dut D3D11_OPTIONS3 query failed hr=0x%08lx", (unsigned long)hr);
      return 0;
   }
   if (!od.VPAndRTArrayIndexFromAnyShaderFeedingRasterizer) {
      snprintf(why, whysz, "dut VPAndRTArrayIndexFromAnyShaderFeedingRasterizer=0");
      return 0;
   }
   hr = ref->dev->lpVtbl->CheckFeatureSupport(ref->dev, D3D11_FEATURE_D3D11_OPTIONS3, &orr, (UINT)sizeof(orr));
   if (FAILED(hr) || !orr.VPAndRTArrayIndexFromAnyShaderFeedingRasterizer) {
      snprintf(why, whysz, "ref VPAndRTArrayIndexFromAnyShaderFeedingRasterizer=0 (query hr=0x%08lx)",
               (unsigned long)hr);
      return 0;
   }
   return 1;
}

/* 同上，不满足时整项记 SKIP。返回 1 = 可运行，0 = 跳过，det 写原因。 */
static int
opt_vprt_caps(const char *name, pdev_t *dut, pdev_t *ref, char *det, size_t detsz)
{
   if (!opt_vprt_cap_both(dut, ref, det, detsz)) {
      test_skip(name, det);
      return 0;
   }
   return 1;
}

/* opt_vprt_vs：顶点着色器同时写 SV_ViewportArrayIndex 与 SV_RenderTargetArrayIndex，16 个实例
 * 各写层号 i 与视口号 15−i，逐层比期望图。 */
static void
t_opt_vprt_vs(pdev_t *dut, pdev_t *ref)
{
   ID3DBlob *vs = NULL, *ps = NULL;
   D3D11_VIEWPORT vp[OPT_LAYER_COUNT];
   static const unsigned read16[16] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };
   static const opt_draw_t draws[1] = { { OPT_LAYER_COUNT, 0u } };
   opt_draw_job_t j;
   uint8_t *exp = NULL;
   char det[320] = "";
   int run;

   if (!opt_vprt_caps("opt_vprt_vs", dut, ref, det, sizeof(det))) {
      goto done;
   }
   g_step = "opt_vprt_vs compile";
   vs = compile_hlsl(OPT_HLSL_COLOR OPT_HLSL_VS_BOTH, "opt_vs_both", "vs_5_0");
   ps = compile_hlsl(OPT_HLSL_PS, "opt_ps", "ps_5_0");
   if (!vs || !ps) {
      test_skip("opt_vprt_vs", "no D3DCompile / shader compile failed, see line above");
      goto done;
   }

   opt_layer_viewports(vp);
   memset(&j, 0, sizeof(j));
   j.vs = vs;
   j.ps = ps;
   j.vp = vp;
   j.nvp = OPT_LAYER_COUNT;
   j.topo = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
   j.w = OPT_LAYER_W;
   j.h = OPT_LAYER_H;
   j.layers = OPT_LAYER_COUNT;
   j.draws = draws;
   j.ndraws = 1;
   j.read = read16;
   j.nread = OPT_LAYER_COUNT;

   exp = malloc(OPT_LAYER_COUNT * OPT_LAYER_W * OPT_LAYER_H * 4u);
   if (!exp) {
      test_fail("opt_vprt_vs", "malloc failed");
      goto done;
   }
   opt_layer_expected(exp, OPT_LAYER_COUNT, vp);
   g_step = "opt_vprt_vs run";
   run = opt_run_pair("opt_vprt_vs", dut, ref, &j, exp, 0, det, sizeof(det));
   if (run == 0) {
      test_pass("opt_vprt_vs", "VS writes viewport and render target array index, 16 layers match per layer");
   } else if (run == 2) {
      test_skip("opt_vprt_vs", det);
   } else {
      test_fail("opt_vprt_vs", det);
   }
done:
   free(exp);
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
}

/* opt_vprt_ds：域着色器同时写两个下标，层号取实例号、视口号取 15 减实例号。外壳或域着色器
 * 建不成时整项 SKIP。 */
static void
t_opt_vprt_ds(pdev_t *dut, pdev_t *ref)
{
   ID3DBlob *vs = NULL, *hs = NULL, *ds = NULL, *ps = NULL;
   D3D11_VIEWPORT vp[OPT_LAYER_COUNT];
   static const unsigned read16[16] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };
   static const opt_draw_t draws[1] = { { OPT_LAYER_COUNT, 0u } };
   opt_draw_job_t j;
   uint8_t *exp = NULL;
   char det[320] = "";
   int run;

   if (!opt_vprt_caps("opt_vprt_ds", dut, ref, det, sizeof(det))) {
      goto done;
   }
   g_step = "opt_vprt_ds compile";
   vs = compile_hlsl(OPT_HLSL_TESS_VS, "opt_tess_vs", "vs_5_0");
   hs = compile_hlsl(OPT_HLSL_HS, "opt_hs", "hs_5_0");
   ds = compile_hlsl(OPT_HLSL_COLOR OPT_HLSL_DS, "opt_ds", "ds_5_0");
   ps = compile_hlsl(OPT_HLSL_PS, "opt_ps", "ps_5_0");
   if (!vs || !hs || !ds || !ps) {
      test_skip("opt_vprt_ds", "no D3DCompile / shader compile failed, see line above");
      goto done;
   }

   opt_layer_viewports(vp);
   memset(&j, 0, sizeof(j));
   j.vs = vs;
   j.hs = hs;
   j.ds = ds;
   j.ps = ps;
   j.vp = vp;
   j.nvp = OPT_LAYER_COUNT;
   j.topo = D3D11_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST;
   j.w = OPT_LAYER_W;
   j.h = OPT_LAYER_H;
   j.layers = OPT_LAYER_COUNT;
   j.draws = draws;
   j.ndraws = 1;
   j.read = read16;
   j.nread = OPT_LAYER_COUNT;

   exp = malloc(OPT_LAYER_COUNT * OPT_LAYER_W * OPT_LAYER_H * 4u);
   if (!exp) {
      test_fail("opt_vprt_ds", "malloc failed");
      goto done;
   }
   opt_layer_expected(exp, OPT_LAYER_COUNT, vp);
   g_step = "opt_vprt_ds run";
   run = opt_run_pair("opt_vprt_ds", dut, ref, &j, exp, 1, det, sizeof(det));
   if (run == 0) {
      test_pass("opt_vprt_ds", "DS writes viewport and render target array index, 16 layers match per layer");
   } else if (run == 2) {
      test_skip("opt_vprt_ds", det);
   } else {
      test_fail("opt_vprt_ds", det);
   }
done:
   free(exp);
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
}

/* ---- 单视口写视口号与像素着色器读层号 --------------------------------------------------------------- */

/* opt_vpidx_one 的两个普通 varying：分量都是 k/255。像素着色器输出 (a.x, b.y, a.z, 1)：普通 varying
 * 整体错开一槽时 b 读成 a、a 读成没写过的槽，G 从 40 变成 128，R、B 也不对。 */
#define OPT_VPIDX_R 64u
#define OPT_VPIDX_G 40u
#define OPT_VPIDX_B 192u
#define OPT_HLSL_VPIDX_AB                                                                                         \
   "static const float4 opt_a = float4(64.0, 128.0, 192.0, 255.0) / 255.0;\n"                                     \
   "static const float4 opt_b = float4(200.0, 40.0, 100.0, 255.0) / 255.0;\n"

/* 顶点着色器写视口号：取实例号，只画一个实例，取值为 0。o1、o2 是两个普通 varying，o3.x 是视口号。 */
#define OPT_HLSL_VS_VPIDX                                                                                         \
   "struct O { float4 pos : SV_Position; float4 a : COLOR0; float4 b : COLOR1;"                                   \
   " uint vp : SV_ViewportArrayIndex; };\n"                                                                       \
   "O opt_vs_vpidx(uint vid : SV_VertexID, uint iid : SV_InstanceID) {\n"                                         \
   "  float2 v = float2(vid == 1u ? 3.0f : -1.0f, vid == 2u ? 3.0f : -1.0f);\n"                                 \
   "  O o;\n"                                                                                                     \
   "  o.pos = float4(v, 0.0f, 1.0f);\n"                                                                           \
   "  o.a = opt_a;\n"                                                                                             \
   "  o.b = opt_b;\n"                                                                                             \
   "  o.vp = iid;\n"                                                                                              \
   "  return o;\n"                                                                                                \
   "}\n"

/* 几何着色器写视口号：同上，视口号取实例号（0）。 */
#define OPT_HLSL_GS_VPIDX                                                                                         \
   "struct GI { float4 pos : SV_Position; uint iid : TEXCOORD0; };\n"                                             \
   "struct GO { float4 pos : SV_Position; float4 a : COLOR0; float4 b : COLOR1;"                                  \
   " uint vp : SV_ViewportArrayIndex; };\n"                                                                       \
   "[maxvertexcount(3)]\n"                                                                                        \
   "void opt_gs_vpidx(triangle GI i[3], inout TriangleStream<GO> s) {\n"                                          \
   "  GO o;\n"                                                                                                    \
   "  o.a = opt_a;\n"                                                                                             \
   "  o.b = opt_b;\n"                                                                                             \
   "  o.vp = i[0].iid;\n"                                                                                         \
   "  o.pos = i[0].pos; s.Append(o);\n"                                                                         \
   "  o.pos = i[1].pos; s.Append(o);\n"                                                                         \
   "  o.pos = i[2].pos; s.Append(o);\n"                                                                         \
   "  s.RestartStrip();\n"                                                                                        \
   "}\n"

/* 像素着色器只读两个普通 varying，不读视口号。 */
#define OPT_HLSL_PS_AB                                                                                            \
   "float4 opt_ps_ab(float4 p : SV_Position, float4 a : COLOR0, float4 b : COLOR1) : SV_Target {\n"               \
   "  return float4(a.x, b.y, a.z, 1.0f);\n"                                                                      \
   "}\n"

/* opt_rtidx_psread 的层数：9 层跨过每 8 层一个 tiler 描述符的分界，第 8 层在第二个描述符里的
 * 层内序号是 0，像素着色器读到的层号仍应是 8。 */
#define OPT_PSREAD_LAYERS 9u

/* 像素着色器读层号的那一层的蓝色码：40 + 13 × 层号，9 层落在 40～144，互不相同。 */
static unsigned
opt_psread_blue(unsigned layer)
{
   return 40u + 13u * layer;
}

/* 顶点着色器写渲染目标数组下标：层号取实例号，颜色按层号算（与 opt_gs_rt 同一套输出）。 */
#define OPT_HLSL_VS_RT                                                                                            \
   "struct O { float4 pos : SV_Position; float4 col : COLOR0; uint rt : SV_RenderTargetArrayIndex; };\n"          \
   "O opt_vs_rt(uint vid : SV_VertexID, uint iid : SV_InstanceID) {\n"                                            \
   "  float2 v = float2(vid == 1u ? 3.0f : -1.0f, vid == 2u ? 3.0f : -1.0f);\n"                                 \
   "  O o;\n"                                                                                                     \
   "  o.pos = float4(v, 0.0f, 1.0f);\n"                                                                           \
   "  o.col = opt_color(iid);\n"                                                                                  \
   "  o.rt = iid;\n"                                                                                              \
   "  return o;\n"                                                                                                \
   "}\n"

/* 像素着色器读 SV_RenderTargetArrayIndex 与普通 varying：R、G 取前一阶段按层号算的颜色，B 取读到的
 * 层号算出的蓝色码。层号读错时 B 不对；颜色错开一槽时 R、G 不对。 */
#define OPT_HLSL_PS_RT                                                                                            \
   "float4 opt_ps_rt(float4 p : SV_Position, float4 col : COLOR0,"                                                \
   " uint rt : SV_RenderTargetArrayIndex) : SV_Target {\n"                                                        \
   "  return float4(col.x, col.y, (float)(40u + rt * 13u) / 255.0, 1.0f);\n"                                    \
   "}\n"

/* opt_vpidx_one：只设一个视口，先由顶点着色器、再由几何着色器写 SV_ViewportArrayIndex（取实例号，
 * 只画一个实例，值为 0），同时输出两个普通 varying，像素着色器只按普通 varying 出色，与期望图和
 * 参照侧逐像素比。测的是单视口的绘制里视口号占 vary 缓冲的槽、像素着色器读普通 varying 的槽号要
 * 与之对齐的路径。顶点着色器写视口号要两侧的 VPAndRTArrayIndexFromAnyShaderFeedingRasterizer 都为 1，
 * 不满足时只运行几何着色器那一段，判据行写明顶点那一段没运行的原因。 */
static void
t_opt_vpidx_one(pdev_t *dut, pdev_t *ref)
{
   ID3DBlob *vs = NULL, *vs_gs = NULL, *gs = NULL, *ps = NULL;
   static const D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)OPT_RT_W, (float)OPT_RT_H, 0.0f, 1.0f };
   static const unsigned read1[1] = { 0u };
   static const opt_draw_t draws1[1] = { { 1u, 0u } };
   opt_draw_job_t j;
   uint8_t exp[OPT_RT_BYTES];
   char why[160] = "";
   char sub[320] = "";
   char det[320] = "";
   int run, ok = 1, vs_stage;

   g_step = "opt_vpidx_one compile";
   vs = compile_hlsl(OPT_HLSL_VPIDX_AB OPT_HLSL_VS_VPIDX, "opt_vs_vpidx", "vs_5_0");
   vs_gs = compile_hlsl(OPT_HLSL_COLOR OPT_HLSL_VS, "opt_vs", "vs_5_0");
   gs = compile_hlsl(OPT_HLSL_VPIDX_AB OPT_HLSL_GS_VPIDX, "opt_gs_vpidx", "gs_5_0");
   ps = compile_hlsl(OPT_HLSL_PS_AB, "opt_ps_ab", "ps_5_0");
   if (!vs || !vs_gs || !gs || !ps) {
      test_skip("opt_vpidx_one", "no D3DCompile / shader compile failed, see line above");
      goto done;
   }

   for (unsigned i = 0; i < OPT_RT_W * OPT_RT_H; i++) {
      exp[i * 4u + 0u] = (uint8_t)OPT_VPIDX_R;
      exp[i * 4u + 1u] = (uint8_t)OPT_VPIDX_G;
      exp[i * 4u + 2u] = (uint8_t)OPT_VPIDX_B;
      exp[i * 4u + 3u] = 255u;
   }

   memset(&j, 0, sizeof(j));
   j.ps = ps;
   j.vp = &vp;
   j.nvp = 1;
   j.topo = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
   j.w = OPT_RT_W;
   j.h = OPT_RT_H;
   j.layers = 1u;
   j.draws = draws1;
   j.ndraws = 1;
   j.read = read1;
   j.nread = 1u;

   vs_stage = opt_vprt_cap_both(dut, ref, why, sizeof(why));
   if (vs_stage) {
      j.vs = vs;
      j.diag_phase = "vertex shader";
      g_step = "opt_vpidx_one vertex shader";
      run = opt_run_pair("opt_vpidx_one", dut, ref, &j, exp, 0, sub, sizeof(sub));
      if (run != 0) {
         snprintf(det, sizeof(det), "vertex shader: %s", sub);
         ok = 0;
      }
   }

   j.vs = vs_gs;
   j.gs = gs;
   j.diag_phase = "geometry shader";
   g_step = "opt_vpidx_one geometry shader";
   run = opt_run_pair("opt_vpidx_one", dut, ref, &j, exp, 0, sub, sizeof(sub));
   if (run != 0 && ok) {
      snprintf(det, sizeof(det), "geometry shader: %s", sub);
      ok = 0;
   }

   if (!ok) {
      test_fail("opt_vpidx_one", det);
   } else if (vs_stage) {
      test_pass("opt_vpidx_one", "one viewport, VS and GS write SV_ViewportArrayIndex=0 with two generic varyings,"
                                 " 256 pixels match per stage, tolerance 1");
   } else {
      snprintf(det, sizeof(det), "one viewport, GS writes SV_ViewportArrayIndex=0 with two generic varyings,"
                                 " 256 pixels match; VS stage not run: %s", why);
      test_pass("opt_vpidx_one", det);
   }
done:
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (gs) {
      gs->lpVtbl->Release(gs);
   }
   if (vs_gs) {
      vs_gs->lpVtbl->Release(vs_gs);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
}

/* opt_rtidx_psread：9 层二维数组、一个视口。几何着色器按实例号写 SV_RenderTargetArrayIndex（每个
 * 图元一层），像素着色器读 SV_RenderTargetArrayIndex 并与普通 varying 一起出色，逐层与期望图和参照侧
 * 比；随后顶点着色器写同样的下标再画一遍。测的是像素着色器读层号的取值来源（层号不经 vary 缓冲）。
 * 顶点那一遍要两侧的 VPAndRTArrayIndexFromAnyShaderFeedingRasterizer 都为 1，不满足时只运行几何着色器
 * 那一遍，判据行写明原因。 */
static void
t_opt_rtidx_psread(pdev_t *dut, pdev_t *ref)
{
   ID3DBlob *vs_gs = NULL, *gs = NULL, *vs = NULL, *ps = NULL;
   static const D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)OPT_RT_W, (float)OPT_RT_H, 0.0f, 1.0f };
   static const unsigned read9[OPT_PSREAD_LAYERS] = { 0, 1, 2, 3, 4, 5, 6, 7, 8 };
   static const opt_draw_t draws9[1] = { { OPT_PSREAD_LAYERS, 0u } };
   opt_draw_job_t j;
   uint8_t *exp = NULL;
   char why[160] = "";
   char sub[320] = "";
   char det[320] = "";
   int run, ok = 1, vs_stage;

   g_step = "opt_rtidx_psread compile";
   vs_gs = compile_hlsl(OPT_HLSL_COLOR OPT_HLSL_VS, "opt_vs", "vs_5_0");
   gs = compile_hlsl(OPT_HLSL_COLOR OPT_HLSL_GS_RT, "opt_gs_rt", "gs_5_0");
   vs = compile_hlsl(OPT_HLSL_COLOR OPT_HLSL_VS_RT, "opt_vs_rt", "vs_5_0");
   ps = compile_hlsl(OPT_HLSL_PS_RT, "opt_ps_rt", "ps_5_0");
   if (!vs_gs || !gs || !vs || !ps) {
      test_skip("opt_rtidx_psread", "no D3DCompile / shader compile failed, see line above");
      goto done;
   }

   exp = malloc(OPT_PSREAD_LAYERS * OPT_RT_BYTES);
   if (!exp) {
      test_fail("opt_rtidx_psread", "malloc failed");
      goto done;
   }
   for (unsigned l = 0; l < OPT_PSREAD_LAYERS; l++) {
      uint8_t *layer = exp + (SIZE_T)l * OPT_RT_BYTES;
      opt_paint(layer, OPT_RT_W, OPT_RT_H, 0u, 0u, OPT_RT_W, OPT_RT_H, l);
      for (unsigned i = 0; i < OPT_RT_W * OPT_RT_H; i++) {
         layer[i * 4u + 2u] = (uint8_t)opt_psread_blue(l);
      }
   }

   memset(&j, 0, sizeof(j));
   j.vs = vs_gs;
   j.gs = gs;
   j.ps = ps;
   j.vp = &vp;
   j.nvp = 1;
   j.topo = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
   j.w = OPT_RT_W;
   j.h = OPT_RT_H;
   j.layers = OPT_PSREAD_LAYERS;
   j.draws = draws9;
   j.ndraws = 1;
   j.read = read9;
   j.nread = OPT_PSREAD_LAYERS;
   j.diag_phase = "geometry shader";
   g_step = "opt_rtidx_psread geometry shader";
   run = opt_run_pair("opt_rtidx_psread", dut, ref, &j, exp, 0, sub, sizeof(sub));
   if (run != 0) {
      snprintf(det, sizeof(det), "geometry shader: %s", sub);
      ok = 0;
   }

   vs_stage = opt_vprt_cap_both(dut, ref, why, sizeof(why));
   if (vs_stage) {
      j.vs = vs;
      j.gs = NULL;
      j.diag_phase = "vertex shader";
      g_step = "opt_rtidx_psread vertex shader";
      run = opt_run_pair("opt_rtidx_psread", dut, ref, &j, exp, 0, sub, sizeof(sub));
      if (run != 0 && ok) {
         snprintf(det, sizeof(det), "vertex shader: %s", sub);
         ok = 0;
      }
   }

   if (!ok) {
      test_fail("opt_rtidx_psread", det);
   } else if (vs_stage) {
      test_pass("opt_rtidx_psread", "GS and VS write SV_RenderTargetArrayIndex, PS reads it with a generic varying,"
                                    " 9 layers match per layer, tolerance 1");
   } else {
      snprintf(det, sizeof(det), "GS writes SV_RenderTargetArrayIndex, PS reads it with a generic varying,"
                                 " 9 layers match per layer; VS stage not run: %s", why);
      test_pass("opt_rtidx_psread", det);
   }
done:
   free(exp);
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (gs) {
      gs->lpVtbl->Release(gs);
   }
   if (vs_gs) {
      vs_gs->lpVtbl->Release(vs_gs);
   }
}

/* ---- 裁剪距离、域着色器不写视口号与越界下标 ------------------------------------------------------------ */

/* 矩形 [x0, x1) × [y0, y1) 内的像素涂成给定的 RGB，alpha 为 255。 */
static void
opt_fill_rgb(uint8_t *p, unsigned w, unsigned h, unsigned x0, unsigned y0, unsigned x1, unsigned y1, unsigned r,
             unsigned g, unsigned b)
{
   for (unsigned y = y0; y < y1 && y < h; y++) {
      for (unsigned x = x0; x < x1 && x < w; x++) {
         uint8_t *px = p + ((SIZE_T)y * w + x) * 4u;
         px[0] = (uint8_t)r;
         px[1] = (uint8_t)g;
         px[2] = (uint8_t)b;
         px[3] = 255u;
      }
   }
}

/* 裁剪距离的两个分量：x 分量在 NDC 的 x < -0.5 处为负，y 分量在 y > 0.5 处为负。16×16 的目标上
 * 左边 4 列与上边 4 行被裁掉；裁剪边落在像素边界上，离两侧的像素中心各半个像素。 */
#define OPT_CLIP_EDGE 4u
#define OPT_HLSL_CLIP "float2 opt_clip(float2 v) { return float2(v.x + 0.5f, 0.5f - v.y); }\n"

/* 顶点着色器写裁剪距离与两个普通 varying（与 opt_vpidx_one 同一对颜色）。 */
#define OPT_HLSL_VS_CLIP                                                                                          \
   "struct O { float4 pos : SV_Position; float4 a : COLOR0; float4 b : COLOR1;"                                   \
   " float2 clip : SV_ClipDistance0; };\n"                                                                        \
   "O opt_vs_clip(uint vid : SV_VertexID) {\n"                                                                    \
   "  float2 v = float2(vid == 1u ? 3.0f : -1.0f, vid == 2u ? 3.0f : -1.0f);\n"                                 \
   "  O o;\n"                                                                                                     \
   "  o.pos = float4(v, 0.0f, 1.0f);\n"                                                                           \
   "  o.a = opt_a;\n"                                                                                             \
   "  o.b = opt_b;\n"                                                                                             \
   "  o.clip = opt_clip(v);\n"                                                                                    \
   "  return o;\n"                                                                                                \
   "}\n"

/* 几何着色器写裁剪距离：按每个顶点的位置算。 */
#define OPT_HLSL_GS_CLIP                                                                                          \
   "struct GI { float4 pos : SV_Position; uint iid : TEXCOORD0; };\n"                                             \
   "struct GO { float4 pos : SV_Position; float4 a : COLOR0; float4 b : COLOR1;"                                  \
   " float2 clip : SV_ClipDistance0; };\n"                                                                        \
   "[maxvertexcount(3)]\n"                                                                                        \
   "void opt_gs_clip(triangle GI i[3], inout TriangleStream<GO> s) {\n"                                           \
   "  GO o;\n"                                                                                                    \
   "  o.a = opt_a;\n"                                                                                             \
   "  o.b = opt_b;\n"                                                                                             \
   "  for (uint k = 0u; k < 3u; k++) {\n"                                                                         \
   "    o.pos = i[k].pos;\n"                                                                                      \
   "    o.clip = opt_clip(i[k].pos.xy);\n"                                                                        \
   "    s.Append(o);\n"                                                                                           \
   "  }\n"                                                                                                        \
   "  s.RestartStrip();\n"                                                                                        \
   "}\n"

/* 域着色器写裁剪距离：按插值出的位置算。细分因子全 1，输出就是三个控制点围成的全屏三角。 */
#define OPT_HLSL_DS_CLIP                                                                                          \
   "struct HO { float3 pos : POSITION; uint iid : TEXCOORD0; };\n"                                                \
   "struct HP { float edges[3] : SV_TessFactor; float inside : SV_InsideTessFactor; };\n"                          \
   "struct DO { float4 pos : SV_Position; float4 a : COLOR0; float4 b : COLOR1;"                                  \
   " float2 clip : SV_ClipDistance0; };\n"                                                                        \
   "[domain(\"tri\")]\n"                                                                                          \
   "DO opt_ds_clip(HP pc, float3 dl : SV_DomainLocation, const OutputPatch<HO, 3> p) {\n"                         \
   "  float3 q = p[0].pos * dl.x + p[1].pos * dl.y + p[2].pos * dl.z;\n"                                          \
   "  DO o;\n"                                                                                                    \
   "  o.pos = float4(q, 1.0f);\n"                                                                                 \
   "  o.a = opt_a;\n"                                                                                             \
   "  o.b = opt_b;\n"                                                                                             \
   "  o.clip = opt_clip(q.xy);\n"                                                                                 \
   "  return o;\n"                                                                                                \
   "}\n"

/* 域着色器只写位置与两个普通 varying，不写视口号。 */
#define OPT_HLSL_DS_AB                                                                                            \
   "struct HO { float3 pos : POSITION; uint iid : TEXCOORD0; };\n"                                                \
   "struct HP { float edges[3] : SV_TessFactor; float inside : SV_InsideTessFactor; };\n"                          \
   "struct DO { float4 pos : SV_Position; float4 a : COLOR0; float4 b : COLOR1; };\n"                             \
   "[domain(\"tri\")]\n"                                                                                          \
   "DO opt_ds_ab(HP pc, float3 dl : SV_DomainLocation, const OutputPatch<HO, 3> p) {\n"                           \
   "  DO o;\n"                                                                                                    \
   "  o.pos = float4(p[0].pos * dl.x + p[1].pos * dl.y + p[2].pos * dl.z, 1.0f);\n"                               \
   "  o.a = opt_a;\n"                                                                                             \
   "  o.b = opt_b;\n"                                                                                             \
   "  return o;\n"                                                                                                \
   "}\n"

/* opt_clipdist 多视口那几遍的 16 个视口：0 号铺满目标，其余 15 个是 4×4 的小格。着色器不写视口号，
 * 按 D3D 规则都用 0 号视口；用错视口时图形缩进小格，与期望图不符。 */
static void
opt_clip_viewports(D3D11_VIEWPORT vp[OPT_VP_COUNT])
{
   for (unsigned i = 0; i < OPT_VP_COUNT; i++) {
      vp[i].TopLeftX = i == 0u ? 0.0f : (float)((i % 4u) * 4u);
      vp[i].TopLeftY = i == 0u ? 0.0f : (float)((i / 4u) * 4u);
      vp[i].Width = i == 0u ? (float)OPT_RT_W : 4.0f;
      vp[i].Height = i == 0u ? (float)OPT_RT_H : 4.0f;
      vp[i].MinDepth = 0.0f;
      vp[i].MaxDepth = 1.0f;
   }
}

/* opt_clipdist：顶点、几何、域着色器各一遍写两个分量的 SV_ClipDistance 与两个普通 varying，像素
 * 着色器只读普通 varying，整幅与期望图和参照侧逐像素比。先按一个视口运行三遍，再按 16 个视口运行三遍
 * （着色器不写视口号，都用 0 号视口）。panfrost 的活动视口个数只增不减，一个视口的三遍必须在前。
 * 测的是裁剪距离是否参与裁剪，以及写裁剪距离的顶点程序与只读普通 varying 的像素着色器的槽号是否
 * 对齐。外壳或域着色器建不成时只跳过域着色器那两遍，判据行写明原因。 */
static void
t_opt_clipdist(pdev_t *dut, pdev_t *ref)
{
   static const char *const stage_names[3] = { "vertex shader", "geometry shader", "domain shader" };
   ID3DBlob *vs = NULL, *vs_gs = NULL, *gs = NULL, *vs_tess = NULL, *hs = NULL, *ds = NULL, *ps = NULL;
   static const D3D11_VIEWPORT vp1 = { 0.0f, 0.0f, (float)OPT_RT_W, (float)OPT_RT_H, 0.0f, 1.0f };
   D3D11_VIEWPORT vp16[OPT_VP_COUNT];
   static const unsigned read1[1] = { 0u };
   static const opt_draw_t draws1[1] = { { 1u, 0u } };
   opt_draw_job_t j;
   uint8_t exp[OPT_RT_BYTES];
   char phase[64] = "";
   char sub[320] = "";
   char det[400] = "";
   char ds_why[320] = "";
   int run, ok = 1, ds_skipped = 0;

   g_step = "opt_clipdist compile";
   vs = compile_hlsl(OPT_HLSL_VPIDX_AB OPT_HLSL_CLIP OPT_HLSL_VS_CLIP, "opt_vs_clip", "vs_5_0");
   vs_gs = compile_hlsl(OPT_HLSL_COLOR OPT_HLSL_VS, "opt_vs", "vs_5_0");
   gs = compile_hlsl(OPT_HLSL_VPIDX_AB OPT_HLSL_CLIP OPT_HLSL_GS_CLIP, "opt_gs_clip", "gs_5_0");
   vs_tess = compile_hlsl(OPT_HLSL_TESS_VS, "opt_tess_vs", "vs_5_0");
   hs = compile_hlsl(OPT_HLSL_HS, "opt_hs", "hs_5_0");
   ds = compile_hlsl(OPT_HLSL_VPIDX_AB OPT_HLSL_CLIP OPT_HLSL_DS_CLIP, "opt_ds_clip", "ds_5_0");
   ps = compile_hlsl(OPT_HLSL_PS_AB, "opt_ps_ab", "ps_5_0");
   if (!vs || !vs_gs || !gs || !vs_tess || !hs || !ds || !ps) {
      test_skip("opt_clipdist", "no D3DCompile / shader compile failed, see line above");
      goto done;
   }

   opt_clear_pixels(exp, OPT_RT_W * OPT_RT_H);
   opt_fill_rgb(exp, OPT_RT_W, OPT_RT_H, OPT_CLIP_EDGE, OPT_CLIP_EDGE, OPT_RT_W, OPT_RT_H, OPT_VPIDX_R,
                OPT_VPIDX_G, OPT_VPIDX_B);
   opt_clip_viewports(vp16);

   for (unsigned v = 0; v < 2u; v++) {
      for (unsigned s = 0; s < 3u; s++) {
         if (s == 2u && ds_skipped) {
            continue;
         }
         memset(&j, 0, sizeof(j));
         j.ps = ps;
         j.vp = v == 0u ? &vp1 : vp16;
         j.nvp = v == 0u ? 1u : OPT_VP_COUNT;
         j.topo = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
         j.w = OPT_RT_W;
         j.h = OPT_RT_H;
         j.layers = 1u;
         j.draws = draws1;
         j.ndraws = 1;
         j.read = read1;
         j.nread = 1u;
         if (s == 0u) {
            j.vs = vs;
         } else if (s == 1u) {
            j.vs = vs_gs;
            j.gs = gs;
         } else {
            j.vs = vs_tess;
            j.hs = hs;
            j.ds = ds;
            j.topo = D3D11_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST;
         }
         snprintf(phase, sizeof(phase), "%s, %u viewport(s)", stage_names[s], j.nvp);
         j.diag_phase = phase;
         g_step = "opt_clipdist draw";
         run = opt_run_pair("opt_clipdist", dut, ref, &j, exp, s == 2u, sub, sizeof(sub));
         if (run == 2) {
            ds_skipped = 1;
            snprintf(ds_why, sizeof(ds_why), "%s", sub);
         } else if (run != 0 && ok) {
            snprintf(det, sizeof(det), "%s: %s", phase, sub);
            ok = 0;
         }
      }
   }

   if (!ok) {
      test_fail("opt_clipdist", det);
   } else if (!ds_skipped) {
      test_pass("opt_clipdist", "VS, GS and DS write SV_ClipDistance (left and top quarter clipped) with two generic"
                                " varyings, PS reads the varyings only; 1 and 16 viewports, 256 pixels match per"
                                " pass, tolerance 1");
   } else {
      snprintf(det, sizeof(det), "VS and GS write SV_ClipDistance with two generic varyings, 1 and 16 viewports,"
                                 " 256 pixels match per pass; DS passes not run: %s", ds_why);
      test_pass("opt_clipdist", det);
   }
done:
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (ds) {
      ds->lpVtbl->Release(ds);
   }
   if (hs) {
      hs->lpVtbl->Release(hs);
   }
   if (vs_tess) {
      vs_tess->lpVtbl->Release(vs_tess);
   }
   if (gs) {
      gs->lpVtbl->Release(gs);
   }
   if (vs_gs) {
      vs_gs->lpVtbl->Release(vs_gs);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
}

/* opt_vp16_ds 的视口与裁剪框：视口取 opt_vprt_* 的 16 个 12×12 格子，裁剪框在视口内左上缩进
 * 1～2 个像素、右下缩进 1 个像素。 */
static void
opt_vp16_ds_state(D3D11_VIEWPORT vp[OPT_LAYER_COUNT], D3D11_RECT sc[OPT_LAYER_COUNT])
{
   opt_layer_viewports(vp);
   for (unsigned i = 0; i < OPT_LAYER_COUNT; i++) {
      const unsigned x = (unsigned)vp[i].TopLeftX;
      const unsigned y = (unsigned)vp[i].TopLeftY;
      const unsigned w = (unsigned)vp[i].Width;
      const unsigned hh = (unsigned)vp[i].Height;
      sc[i].left = (LONG)(x + 1u + (i % 2u));
      sc[i].top = (LONG)(y + 1u + ((i / 2u) % 2u));
      sc[i].right = (LONG)(x + w - 1u);
      sc[i].bottom = (LONG)(y + hh - 1u);
   }
}

/* opt_vp16_ds：16 个视口与 16 个裁剪框各不相同，曲面细分绘制，域着色器只写位置与两个普通 varying、
 * 不写视口号，像素着色器只读普通 varying。按 D3D 规则图元用 0 号视口与 0 号裁剪框，整幅只涂 0 号
 * 裁剪框。测的是多视口时光栅化前的最后一个阶段是域着色器且不写视口号时用的视口与裁剪框。外壳或
 * 域着色器建不成时整项 SKIP。 */
static void
t_opt_vp16_ds(pdev_t *dut, pdev_t *ref)
{
   ID3DBlob *vs = NULL, *hs = NULL, *ds = NULL, *ps = NULL;
   D3D11_VIEWPORT vp[OPT_LAYER_COUNT];
   D3D11_RECT sc[OPT_LAYER_COUNT];
   static const unsigned read1[1] = { 0u };
   static const opt_draw_t draws1[1] = { { 1u, 0u } };
   opt_draw_job_t j;
   uint8_t *exp = NULL;
   char det[320] = "";
   int run;

   g_step = "opt_vp16_ds compile";
   vs = compile_hlsl(OPT_HLSL_TESS_VS, "opt_tess_vs", "vs_5_0");
   hs = compile_hlsl(OPT_HLSL_HS, "opt_hs", "hs_5_0");
   ds = compile_hlsl(OPT_HLSL_VPIDX_AB OPT_HLSL_DS_AB, "opt_ds_ab", "ds_5_0");
   ps = compile_hlsl(OPT_HLSL_PS_AB, "opt_ps_ab", "ps_5_0");
   if (!vs || !hs || !ds || !ps) {
      test_skip("opt_vp16_ds", "no D3DCompile / shader compile failed, see line above");
      goto done;
   }

   opt_vp16_ds_state(vp, sc);
   memset(&j, 0, sizeof(j));
   j.vs = vs;
   j.hs = hs;
   j.ds = ds;
   j.ps = ps;
   j.vp = vp;
   j.nvp = OPT_LAYER_COUNT;
   j.sc = sc;
   j.nsc = OPT_LAYER_COUNT;
   j.scissor = 1;
   j.topo = D3D11_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST;
   j.w = OPT_LAYER_W;
   j.h = OPT_LAYER_H;
   j.layers = 1u;
   j.draws = draws1;
   j.ndraws = 1;
   j.read = read1;
   j.nread = 1u;
   j.diag_phase = "16 viewports";

   exp = malloc((SIZE_T)OPT_LAYER_W * OPT_LAYER_H * 4u);
   if (!exp) {
      test_fail("opt_vp16_ds", "malloc failed");
      goto done;
   }
   opt_clear_pixels(exp, OPT_LAYER_W * OPT_LAYER_H);
   opt_fill_rgb(exp, OPT_LAYER_W, OPT_LAYER_H, (unsigned)sc[0].left, (unsigned)sc[0].top, (unsigned)sc[0].right,
                (unsigned)sc[0].bottom, OPT_VPIDX_R, OPT_VPIDX_G, OPT_VPIDX_B);
   g_step = "opt_vp16_ds run";
   run = opt_run_pair("opt_vp16_ds", dut, ref, &j, exp, 1, det, sizeof(det));
   if (run == 0) {
      test_pass("opt_vp16_ds", "16 viewports/scissors, DS does not write SV_ViewportArrayIndex: viewport and scissor 0"
                               " used, two generic varyings, 4096 pixels match, tolerance 1");
   } else if (run == 2) {
      test_skip("opt_vp16_ds", det);
   } else {
      test_fail("opt_vp16_ds", det);
   }
done:
   free(exp);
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
}

/* opt_vprt_oor 的取值：第 i 个实例写视口号 g_opt_oor_vp[i] 与层号 g_opt_oor_rt[i]，目标 4 层、
 * 16 个视口。D3D11 的规则：视口号不在 0～15 时用 0 号视口与 0 号裁剪框；层号不小于渲染目标视图的
 * 层数时画到第 0 层；像素着色器读到的两个值都是前一阶段写的原值，不夹。257 的低 8 位是 1，只取低
 * 8 位而不夹到 0 时会画到第 1 层。五个实例落到的（层, 视口）互不相同。
 *
 * 顶点着色器那一遍的视口号取 g_opt_oor_vp_vs，都在范围内：WARP 在顶点着色器写越界视口号时不按
 * 上面的规则画（全屏三角只画出 0 号视口格子里的一部分，落在 NDC 内的三角一个像素都不画），
 * 不能当参照。层号两遍相同。HLSL 里的表与这三个数组相同。 */
#define OPT_OOR_LAYERS 4u
#define OPT_OOR_COUNT 5u
static const unsigned g_opt_oor_vp[OPT_OOR_COUNT] = { 5u, 16u, 3u, 0xFFFFFFFFu, 7u };
static const unsigned g_opt_oor_vp_vs[OPT_OOR_COUNT] = { 5u, 0u, 3u, 0u, 7u };
static const unsigned g_opt_oor_rt[OPT_OOR_COUNT] = { 2u, 1u, 4u, 0xFFFFFFFFu, 257u };
#define OPT_HLSL_OOR_TABLE                                                                                        \
   "static const uint opt_oor_vp[5] = { 5u, 16u, 3u, 0xFFFFFFFFu, 7u };\n"                                      \
   "static const uint opt_oor_vp_vs[5] = { 5u, 0u, 3u, 0u, 7u };\n"                                             \
   "static const uint opt_oor_rt[5] = { 2u, 1u, 4u, 0xFFFFFFFFu, 257u };\n"

/* 像素着色器读到的视口号与层号的颜色码：G = 16 + 视口号 % 200，B = 64 + 层号 % 160。表里的原值与
 * 夹到 0 之后的值（16、64）各不相同。 */
static unsigned
opt_oor_green(unsigned vp)
{
   return 16u + vp % 200u;
}

static unsigned
opt_oor_blue(unsigned rt)
{
   return 64u + rt % 160u;
}

/* 几何着色器按实例号查表写两个下标。 */
#define OPT_HLSL_GS_OOR                                                                                           \
   "struct GI { float4 pos : SV_Position; uint iid : TEXCOORD0; };\n"                                             \
   "struct GO { float4 pos : SV_Position; float4 col : COLOR0; uint vp : SV_ViewportArrayIndex;"                   \
   " uint rt : SV_RenderTargetArrayIndex; };\n"                                                                   \
   "[maxvertexcount(3)]\n"                                                                                        \
   "void opt_gs_oor(triangle GI i[3], inout TriangleStream<GO> s) {\n"                                            \
   "  GO o;\n"                                                                                                    \
   "  o.col = opt_color(i[0].iid);\n"                                                                             \
   "  o.vp = opt_oor_vp[i[0].iid];\n"                                                                             \
   "  o.rt = opt_oor_rt[i[0].iid];\n"                                                                             \
   "  o.pos = i[0].pos; s.Append(o);\n"                                                                         \
   "  o.pos = i[1].pos; s.Append(o);\n"                                                                         \
   "  o.pos = i[2].pos; s.Append(o);\n"                                                                         \
   "  s.RestartStrip();\n"                                                                                        \
   "}\n"

/* 顶点着色器按实例号查表写两个下标（要 VPAndRTArrayIndexFromAnyShaderFeedingRasterizer）；视口号
 * 取范围内的那张表。 */
#define OPT_HLSL_VS_OOR                                                                                           \
   "struct O { float4 pos : SV_Position; float4 col : COLOR0; uint vp : SV_ViewportArrayIndex;"                   \
   " uint rt : SV_RenderTargetArrayIndex; };\n"                                                                   \
   "O opt_vs_oor(uint vid : SV_VertexID, uint iid : SV_InstanceID) {\n"                                           \
   "  float2 v = float2(vid == 1u ? 3.0f : -1.0f, vid == 2u ? 3.0f : -1.0f);\n"                                 \
   "  O o;\n"                                                                                                     \
   "  o.pos = float4(v, 0.0f, 1.0f);\n"                                                                           \
   "  o.col = opt_color(iid);\n"                                                                                  \
   "  o.vp = opt_oor_vp_vs[iid];\n"                                                                               \
   "  o.rt = opt_oor_rt[iid];\n"                                                                                  \
   "  return o;\n"                                                                                                \
   "}\n"

/* 像素着色器读两个下标与一个普通 varying：R 取前一阶段按实例号算的颜色，G、B 取读到的视口号与
 * 层号的颜色码。读到夹过的值时 G 或 B 不对；颜色错开一槽时 R 不对。 */
#define OPT_HLSL_PS_OOR                                                                                           \
   "float4 opt_ps_oor(float4 p : SV_Position, float4 col : COLOR0, uint vp : SV_ViewportArrayIndex,"              \
   " uint rt : SV_RenderTargetArrayIndex) : SV_Target {\n"                                                        \
   "  return float4(col.x, (float)(16u + vp % 200u) / 255.0, (float)(64u + rt % 160u) / 255.0, 1.0f);\n"         \
   "}\n"

/* opt_vprt_oor 的期望图：每个实例按规则选视口与层，在该层涂满所选视口的格子。vptab 是这一遍的
 * 视口号表。 */
static void
opt_oor_expected(uint8_t *p, const D3D11_VIEWPORT *vp, const unsigned *vptab)
{
   const unsigned px = OPT_LAYER_W * OPT_LAYER_H;
   opt_clear_pixels(p, OPT_OOR_LAYERS * px);
   for (unsigned i = 0; i < OPT_OOR_COUNT; i++) {
      const unsigned v = vptab[i] < D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE ? vptab[i] : 0u;
      const unsigned l = g_opt_oor_rt[i] < OPT_OOR_LAYERS ? g_opt_oor_rt[i] : 0u;
      const unsigned x0 = (unsigned)vp[v].TopLeftX;
      const unsigned y0 = (unsigned)vp[v].TopLeftY;
      opt_fill_rgb(p + (SIZE_T)l * px * 4u, OPT_LAYER_W, OPT_LAYER_H, x0, y0, x0 + (unsigned)vp[v].Width,
                   y0 + (unsigned)vp[v].Height, opt_color_code(i, 0u), opt_oor_green(vptab[i]),
                   opt_oor_blue(g_opt_oor_rt[i]));
   }
}

/* opt_vprt_oor：4 层二维数组、16 个视口。先由几何着色器按实例号写越界与不越界的视口号和渲染目标
 * 数组下标（取值见 g_opt_oor_vp、g_opt_oor_rt），像素着色器读这两个值与一个普通 varying 出色，逐层
 * 与期望图和参照侧比；随后顶点着色器写范围内的视口号与同样的层号再画一遍。测的是越界下标选用的视口
 * 与层，以及像素着色器读到的值是不是原值。顶点那一遍要两侧的
 * VPAndRTArrayIndexFromAnyShaderFeedingRasterizer 都为 1，不满足时只运行几何着色器那一遍，判据行写明
 * 原因。 */
static void
t_opt_vprt_oor(pdev_t *dut, pdev_t *ref)
{
   ID3DBlob *vs_gs = NULL, *gs = NULL, *vs = NULL, *ps = NULL;
   D3D11_VIEWPORT vp[OPT_LAYER_COUNT];
   static const unsigned read4[OPT_OOR_LAYERS] = { 0u, 1u, 2u, 3u };
   static const opt_draw_t draws[1] = { { OPT_OOR_COUNT, 0u } };
   opt_draw_job_t j;
   uint8_t *exp = NULL;
   char why[160] = "";
   char sub[320] = "";
   char det[400] = "";
   int run, ok = 1, vs_stage;

   g_step = "opt_vprt_oor compile";
   vs_gs = compile_hlsl(OPT_HLSL_COLOR OPT_HLSL_VS, "opt_vs", "vs_5_0");
   gs = compile_hlsl(OPT_HLSL_COLOR OPT_HLSL_OOR_TABLE OPT_HLSL_GS_OOR, "opt_gs_oor", "gs_5_0");
   vs = compile_hlsl(OPT_HLSL_COLOR OPT_HLSL_OOR_TABLE OPT_HLSL_VS_OOR, "opt_vs_oor", "vs_5_0");
   ps = compile_hlsl(OPT_HLSL_PS_OOR, "opt_ps_oor", "ps_5_0");
   if (!vs_gs || !gs || !vs || !ps) {
      test_skip("opt_vprt_oor", "no D3DCompile / shader compile failed, see line above");
      goto done;
   }

   exp = malloc((SIZE_T)OPT_OOR_LAYERS * OPT_LAYER_W * OPT_LAYER_H * 4u);
   if (!exp) {
      test_fail("opt_vprt_oor", "malloc failed");
      goto done;
   }
   opt_layer_viewports(vp);
   opt_oor_expected(exp, vp, g_opt_oor_vp);

   memset(&j, 0, sizeof(j));
   j.vs = vs_gs;
   j.gs = gs;
   j.ps = ps;
   j.vp = vp;
   j.nvp = OPT_LAYER_COUNT;
   j.topo = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
   j.w = OPT_LAYER_W;
   j.h = OPT_LAYER_H;
   j.layers = OPT_OOR_LAYERS;
   j.draws = draws;
   j.ndraws = 1;
   j.read = read4;
   j.nread = OPT_OOR_LAYERS;
   j.diag_phase = "geometry shader";
   g_step = "opt_vprt_oor geometry shader";
   run = opt_run_pair("opt_vprt_oor", dut, ref, &j, exp, 0, sub, sizeof(sub));
   if (run != 0) {
      snprintf(det, sizeof(det), "geometry shader: %s", sub);
      ok = 0;
   }

   vs_stage = opt_vprt_cap_both(dut, ref, why, sizeof(why));
   if (vs_stage) {
      opt_oor_expected(exp, vp, g_opt_oor_vp_vs);
      j.vs = vs;
      j.gs = NULL;
      j.diag_phase = "vertex shader";
      g_step = "opt_vprt_oor vertex shader";
      run = opt_run_pair("opt_vprt_oor", dut, ref, &j, exp, 0, sub, sizeof(sub));
      if (run != 0 && ok) {
         snprintf(det, sizeof(det), "vertex shader: %s", sub);
         ok = 0;
      }
   }

   if (!ok) {
      test_fail("opt_vprt_oor", det);
   } else if (vs_stage) {
      test_pass("opt_vprt_oor", "GS writes viewport index 16/0xffffffff and array index 4/0xffffffff/257 on 4 layers,"
                                " VS writes the same array indices: viewport 0 and layer 0 used, PS reads the written"
                                " values, 4 layers match per layer, tolerance 1");
   } else {
      snprintf(det, sizeof(det), "GS writes viewport index 16/0xffffffff and array index 4/0xffffffff/257 on 4 layers:"
                                 " viewport 0 and layer 0 used, PS reads the written values; VS stage not run: %s",
               why);
      test_pass("opt_vprt_oor", det);
   }
done:
   free(exp);
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (gs) {
      gs->lpVtbl->Release(gs);
   }
   if (vs_gs) {
      vs_gs->lpVtbl->Release(vs_gs);
   }
}

/* ---- 没设过的视口、剔除距离与像素着色器读裁剪距离 ------------------------------------------------------ */

/* opt_vp_unset 的取值：设 4 个视口（opt_layer_viewports 的 0～3 号格子），第 i 个实例由几何着色器写视口号
 * g_opt_unset_vp[i]。D3D11 的规则：没设过的视口各项为 0，视口号在 0～15 之内、不小于设过的视口个数时选到
 * 这样的视口，图元画不出来（视口的 x/y 范围总是隐含一次裁剪）。偶数号实例写 0～3，画进各自的格子；奇数号
 * 实例写 4、8、15，一个像素都不画。HLSL 里的表与这个数组相同。 */
#define OPT_UNSET_NVP 4u
#define OPT_UNSET_COUNT 7u
static const unsigned g_opt_unset_vp[OPT_UNSET_COUNT] = { 0u, 4u, 1u, 8u, 2u, 15u, 3u };

#define OPT_HLSL_GS_UNSET                                                                                         \
   "static const uint opt_unset_vp[7] = { 0u, 4u, 1u, 8u, 2u, 15u, 3u };\n"                                     \
   "struct GI { float4 pos : SV_Position; uint iid : TEXCOORD0; };\n"                                             \
   "struct GO { float4 pos : SV_Position; float4 col : COLOR0; uint vp : SV_ViewportArrayIndex; };\n"             \
   "[maxvertexcount(3)]\n"                                                                                        \
   "void opt_gs_unset(triangle GI i[3], inout TriangleStream<GO> s) {\n"                                          \
   "  GO o;\n"                                                                                                    \
   "  o.col = opt_color(i[0].iid);\n"                                                                             \
   "  o.vp = opt_unset_vp[i[0].iid];\n"                                                                           \
   "  o.pos = i[0].pos; s.Append(o);\n"                                                                         \
   "  o.pos = i[1].pos; s.Append(o);\n"                                                                         \
   "  o.pos = i[2].pos; s.Append(o);\n"                                                                         \
   "  s.RestartStrip();\n"                                                                                        \
   "}\n"

/* opt_vp_unset：64×64 单层、设 4 个 12×12 视口（不开裁剪框），几何着色器按实例号写视口号 0、4、1、8、2、15、3，
 * 与期望图和参照侧逐像素比。期望图只有 0～3 号格子有颜色，各是写该视口号的实例的颜色。测的是视口号在
 * 0～15 之内、不小于设过的视口个数时用的视口：按 0 号视口画会把奇数号实例画进 0 号格子。整组运行时
 * t_opt_all 在这一项之前换一对新设备，设备上从没设过多于 4 个视口；在用过 16 个视口的设备上，运行时把
 * 4～15 号槽清成 0，测不到"没设过"的那条路。 */
static void
t_opt_vp_unset(pdev_t *dut, pdev_t *ref)
{
   ID3DBlob *vs = NULL, *gs = NULL, *ps = NULL;
   D3D11_VIEWPORT vp[OPT_LAYER_COUNT];
   static const unsigned read1[1] = { 0u };
   static const opt_draw_t draws[1] = { { OPT_UNSET_COUNT, 0u } };
   opt_draw_job_t j;
   uint8_t *exp = NULL;
   char det[320] = "";
   int run;

   g_step = "opt_vp_unset compile";
   vs = compile_hlsl(OPT_HLSL_COLOR OPT_HLSL_VS, "opt_vs", "vs_5_0");
   gs = compile_hlsl(OPT_HLSL_COLOR OPT_HLSL_GS_UNSET, "opt_gs_unset", "gs_5_0");
   ps = compile_hlsl(OPT_HLSL_PS, "opt_ps", "ps_5_0");
   if (!vs || !gs || !ps) {
      test_skip("opt_vp_unset", "no D3DCompile / shader compile failed, see line above");
      goto done;
   }

   exp = malloc((SIZE_T)OPT_LAYER_W * OPT_LAYER_H * 4u);
   if (!exp) {
      test_fail("opt_vp_unset", "malloc failed");
      goto done;
   }
   opt_layer_viewports(vp);
   opt_clear_pixels(exp, OPT_LAYER_W * OPT_LAYER_H);
   for (unsigned i = 0; i < OPT_UNSET_COUNT; i++) {
      const unsigned v = g_opt_unset_vp[i];
      if (v >= OPT_UNSET_NVP) {
         continue;
      }
      opt_paint(exp, OPT_LAYER_W, OPT_LAYER_H, (unsigned)vp[v].TopLeftX, (unsigned)vp[v].TopLeftY,
                (unsigned)(vp[v].TopLeftX + vp[v].Width), (unsigned)(vp[v].TopLeftY + vp[v].Height), i);
   }

   memset(&j, 0, sizeof(j));
   j.vs = vs;
   j.gs = gs;
   j.ps = ps;
   j.vp = vp;
   j.nvp = OPT_UNSET_NVP;
   j.topo = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
   j.w = OPT_LAYER_W;
   j.h = OPT_LAYER_H;
   j.layers = 1u;
   j.draws = draws;
   j.ndraws = 1;
   j.read = read1;
   j.nread = 1u;
   j.diag_phase = "4 viewports";
   g_step = "opt_vp_unset run";
   run = opt_run_pair("opt_vp_unset", dut, ref, &j, exp, 0, det, sizeof(det));
   if (run == 0) {
      test_pass("opt_vp_unset", "4 viewports set, GS writes viewport index 0-3 and 4/8/15: indices without a set"
                                " viewport draw nothing, 4096 pixels match, tolerance 1");
   } else if (run == 2) {
      test_skip("opt_vp_unset", det);
   } else {
      test_fail("opt_vp_unset", det);
   }
done:
   free(exp);
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (gs) {
      gs->lpVtbl->Release(gs);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
}

/* opt_culldist 的颜色与剔除距离。两个实例都是全屏三角，实例 0 先画、实例 1 后画，像素着色器输出
 * (a.x, b.y, a.z)：实例 0 是 (64,40,192)，实例 1 是 (220,230,30)。
 *   实例 0：两个剔除距离都有正有负（x 只在 0 号顶点为 +1，y 只在 1 号顶点为 +1，其余顶点 -3），不剔除；
 *           插值后两个分量在屏上大部分像素都小于 0，当成裁剪距离裁时画面只剩左下角。
 *   实例 1：x 有正有负（只在 2 号顶点为 +1），y 三个顶点都是 -1，按 y 剔除整个图元。
 * 另有一个裁剪距离 v.x + 0.5（同 opt_clipdist），裁掉左边 4 列。期望图：左 4 列是清屏黑，其余是实例 0 的
 * 颜色。剔除距离不生效时整幅是实例 1 的颜色。 */
#define OPT_HLSL_CULL                                                                                             \
   "static const float4 opt_c = float4(220.0, 180.0, 30.0, 255.0) / 255.0;\n"                                    \
   "static const float4 opt_d = float4(10.0, 230.0, 60.0, 255.0) / 255.0;\n"                                      \
   "float2 opt_cull(uint k, uint iid) {\n"                                                                        \
   "  if (iid == 0u) return float2(k == 0u ? 1.0f : -3.0f, k == 1u ? 1.0f : -3.0f);\n"                          \
   "  return float2(k == 2u ? 1.0f : -3.0f, -1.0f);\n"                                                           \
   "}\n"

/* 顶点着色器写一个裁剪距离、两个剔除距离与两个普通 varying。 */
#define OPT_HLSL_VS_CULL                                                                                          \
   "struct O { float4 pos : SV_Position; float4 a : COLOR0; float4 b : COLOR1;"                                   \
   " float clip : SV_ClipDistance0; float2 cull : SV_CullDistance0; };\n"                                         \
   "O opt_vs_cull(uint vid : SV_VertexID, uint iid : SV_InstanceID) {\n"                                          \
   "  float2 v = float2(vid == 1u ? 3.0f : -1.0f, vid == 2u ? 3.0f : -1.0f);\n"                                 \
   "  O o;\n"                                                                                                     \
   "  o.pos = float4(v, 0.0f, 1.0f);\n"                                                                           \
   "  o.a = iid == 0u ? opt_a : opt_c;\n"                                                                         \
   "  o.b = iid == 0u ? opt_b : opt_d;\n"                                                                         \
   "  o.clip = v.x + 0.5f;\n"                                                                                     \
   "  o.cull = opt_cull(vid, iid);\n"                                                                             \
   "  return o;\n"                                                                                                \
   "}\n"

/* 几何着色器写同样的裁剪距离与剔除距离：第 k 个输入顶点就是顶点号为 k 的顶点。 */
#define OPT_HLSL_GS_CULL                                                                                          \
   "struct GI { float4 pos : SV_Position; uint iid : TEXCOORD0; };\n"                                             \
   "struct GO { float4 pos : SV_Position; float4 a : COLOR0; float4 b : COLOR1;"                                  \
   " float clip : SV_ClipDistance0; float2 cull : SV_CullDistance0; };\n"                                         \
   "[maxvertexcount(3)]\n"                                                                                        \
   "void opt_gs_cull(triangle GI i[3], inout TriangleStream<GO> s) {\n"                                           \
   "  GO o;\n"                                                                                                    \
   "  o.a = i[0].iid == 0u ? opt_a : opt_c;\n"                                                                    \
   "  o.b = i[0].iid == 0u ? opt_b : opt_d;\n"                                                                    \
   "  for (uint k = 0u; k < 3u; k++) {\n"                                                                         \
   "    o.pos = i[k].pos;\n"                                                                                      \
   "    o.clip = i[k].pos.x + 0.5f;\n"                                                                            \
   "    o.cull = opt_cull(k, i[0].iid);\n"                                                                        \
   "    s.Append(o);\n"                                                                                           \
   "  }\n"                                                                                                        \
   "  s.RestartStrip();\n"                                                                                        \
   "}\n"

/* opt_culldist：16×16、一个视口，顶点着色器与几何着色器各一遍写 SV_CullDistance（两个分量）与一个
 * SV_ClipDistance，画两个实例（取值见上面的 OPT_HLSL_CULL），像素着色器只读两个普通 varying，整幅与期望图和
 * 参照侧逐像素比。测的是剔除距离按图元的全部顶点剔除（任一分量三个顶点都小于 0 就整个丢掉）、不按插值裁，
 * 以及与裁剪距离同在一个寄存器时两者各管各的分量。 */
static void
t_opt_culldist(pdev_t *dut, pdev_t *ref)
{
   static const char *const stage_names[2] = { "vertex shader", "geometry shader" };
   ID3DBlob *vs = NULL, *vs_gs = NULL, *gs = NULL, *ps = NULL;
   static const D3D11_VIEWPORT vp1 = { 0.0f, 0.0f, (float)OPT_RT_W, (float)OPT_RT_H, 0.0f, 1.0f };
   static const unsigned read1[1] = { 0u };
   static const opt_draw_t draws2[1] = { { 2u, 0u } };
   opt_draw_job_t j;
   uint8_t exp[OPT_RT_BYTES];
   char sub[320] = "";
   char det[400] = "";
   int run, ok = 1;

   g_step = "opt_culldist compile";
   vs = compile_hlsl(OPT_HLSL_VPIDX_AB OPT_HLSL_CULL OPT_HLSL_VS_CULL, "opt_vs_cull", "vs_5_0");
   vs_gs = compile_hlsl(OPT_HLSL_COLOR OPT_HLSL_VS, "opt_vs", "vs_5_0");
   gs = compile_hlsl(OPT_HLSL_VPIDX_AB OPT_HLSL_CULL OPT_HLSL_GS_CULL, "opt_gs_cull", "gs_5_0");
   ps = compile_hlsl(OPT_HLSL_PS_AB, "opt_ps_ab", "ps_5_0");
   if (!vs || !vs_gs || !gs || !ps) {
      test_skip("opt_culldist", "no D3DCompile / shader compile failed, see line above");
      goto done;
   }

   opt_clear_pixels(exp, OPT_RT_W * OPT_RT_H);
   opt_fill_rgb(exp, OPT_RT_W, OPT_RT_H, OPT_CLIP_EDGE, 0u, OPT_RT_W, OPT_RT_H, OPT_VPIDX_R, OPT_VPIDX_G,
                OPT_VPIDX_B);

   for (unsigned s = 0; s < 2u; s++) {
      memset(&j, 0, sizeof(j));
      j.vs = s == 0u ? vs : vs_gs;
      j.gs = s == 0u ? NULL : gs;
      j.ps = ps;
      j.vp = &vp1;
      j.nvp = 1u;
      j.topo = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
      j.w = OPT_RT_W;
      j.h = OPT_RT_H;
      j.layers = 1u;
      j.draws = draws2;
      j.ndraws = 1;
      j.read = read1;
      j.nread = 1u;
      j.diag_phase = stage_names[s];
      g_step = "opt_culldist draw";
      run = opt_run_pair("opt_culldist", dut, ref, &j, exp, 0, sub, sizeof(sub));
      if (run != 0 && ok) {
         snprintf(det, sizeof(det), "%s: %s", stage_names[s], sub);
         ok = 0;
      }
   }

   if (ok) {
      test_pass("opt_culldist", "VS and GS write two SV_CullDistance and one SV_ClipDistance: the primitive whose"
                                " second distance is negative at all vertices is culled, the mixed one is drawn"
                                " unclipped, 256 pixels match per pass, tolerance 1");
   } else {
      test_fail("opt_culldist", det);
   }
done:
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (gs) {
      gs->lpVtbl->Release(gs);
   }
   if (vs_gs) {
      vs_gs->lpVtbl->Release(vs_gs);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
}

/* opt_clip_psread 的取值：裁剪距离两个寄存器，SV_ClipDistance0 是 float4 (40,80,120,160)/255，
 * SV_ClipDistance1 是 float2 (200,220)/255，各顶点相同、都大于 0（不裁任何像素）。像素着色器输出
 * (a.x, c1.x, c0.z) = (64,200,120)。两个寄存器读成同一个时 G 读成 c0.x 的 40。顶点着色器的输出与像素着色器
 * 的输入用同一个结构，两侧的寄存器号相同。 */
#define OPT_CLIPREAD_G 200u
#define OPT_CLIPREAD_B 120u
#define OPT_HLSL_CLIPREAD                                                                                         \
   "struct V { float4 pos : SV_Position; float4 a : COLOR0; float4 c0 : SV_ClipDistance0;"                        \
   " float2 c1 : SV_ClipDistance1; };\n"                                                                          \
   "V opt_vs_clipread(uint vid : SV_VertexID) {\n"                                                                \
   "  float2 v = float2(vid == 1u ? 3.0f : -1.0f, vid == 2u ? 3.0f : -1.0f);\n"                                 \
   "  V o;\n"                                                                                                     \
   "  o.pos = float4(v, 0.0f, 1.0f);\n"                                                                           \
   "  o.a = opt_a;\n"                                                                                             \
   "  o.c0 = float4(40.0, 80.0, 120.0, 160.0) / 255.0;\n"                                                         \
   "  o.c1 = float2(200.0, 220.0) / 255.0;\n"                                                                     \
   "  return o;\n"                                                                                                \
   "}\n"                                                                                                          \
   "float4 opt_ps_clipread(V i) : SV_Target {\n"                                                                  \
   "  return float4(i.a.x, i.c1.x, i.c0.z, 1.0f);\n"                                                              \
   "}\n"

/* opt_clip_psread：16×16、一个视口，顶点着色器写两个寄存器的 SV_ClipDistance（语义下标 0 与 1）与一个普通
 * varying，像素着色器读两个寄存器的分量与普通 varying 出色，整幅与期望图和参照侧逐像素比。测的是像素着色器
 * 读裁剪距离时按寄存器选第几组裁剪距离。 */
static void
t_opt_clip_psread(pdev_t *dut, pdev_t *ref)
{
   ID3DBlob *vs = NULL, *ps = NULL;
   static const D3D11_VIEWPORT vp1 = { 0.0f, 0.0f, (float)OPT_RT_W, (float)OPT_RT_H, 0.0f, 1.0f };
   static const unsigned read1[1] = { 0u };
   static const opt_draw_t draws1[1] = { { 1u, 0u } };
   opt_draw_job_t j;
   uint8_t exp[OPT_RT_BYTES];
   char det[320] = "";
   int run;

   g_step = "opt_clip_psread compile";
   vs = compile_hlsl(OPT_HLSL_VPIDX_AB OPT_HLSL_CLIPREAD, "opt_vs_clipread", "vs_5_0");
   ps = compile_hlsl(OPT_HLSL_VPIDX_AB OPT_HLSL_CLIPREAD, "opt_ps_clipread", "ps_5_0");
   if (!vs || !ps) {
      test_skip("opt_clip_psread", "no D3DCompile / shader compile failed, see line above");
      goto done;
   }

   opt_clear_pixels(exp, OPT_RT_W * OPT_RT_H);
   opt_fill_rgb(exp, OPT_RT_W, OPT_RT_H, 0u, 0u, OPT_RT_W, OPT_RT_H, OPT_VPIDX_R, OPT_CLIPREAD_G, OPT_CLIPREAD_B);

   memset(&j, 0, sizeof(j));
   j.vs = vs;
   j.ps = ps;
   j.vp = &vp1;
   j.nvp = 1u;
   j.topo = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
   j.w = OPT_RT_W;
   j.h = OPT_RT_H;
   j.layers = 1u;
   j.draws = draws1;
   j.ndraws = 1;
   j.read = read1;
   j.nread = 1u;
   j.diag_phase = "vertex shader";
   g_step = "opt_clip_psread run";
   run = opt_run_pair("opt_clip_psread", dut, ref, &j, exp, 0, det, sizeof(det));
   if (run == 0) {
      test_pass("opt_clip_psread", "VS writes SV_ClipDistance0 (float4) and SV_ClipDistance1 (float2), PS reads"
                                   " c0.z, c1.x and a generic varying, 256 pixels match, tolerance 1");
   } else if (run == 2) {
      test_skip("opt_clip_psread", det);
   } else {
      test_fail("opt_clip_psread", det);
   }
done:
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
}

/* 两个定向用例共用一次全屏三角绘制。调用方已经编好各阶段并填好 CPU 期望图；这里完整设置作业，
 * 不把外壳或域着色器创建失败降级成 SKIP。 */
static void
opt_clip_case(const char *name, pdev_t *dut, pdev_t *ref, ID3DBlob *vs, ID3DBlob *hs, ID3DBlob *ds,
              ID3DBlob *ps, D3D11_PRIMITIVE_TOPOLOGY topo, const uint8_t *exp, const char *pass_detail)
{
   static const D3D11_VIEWPORT vp1 = { 0.0f, 0.0f, (float)OPT_RT_W, (float)OPT_RT_H, 0.0f, 1.0f };
   static const unsigned read1[1] = { 0u };
   static const opt_draw_t draws1[1] = { { 1u, 0u } };
   opt_draw_job_t j;
   char det[320] = "";
   char step[96];
   int run;

   memset(&j, 0, sizeof(j));
   j.vs = vs;
   j.hs = hs;
   j.ds = ds;
   j.ps = ps;
   j.vp = &vp1;
   j.nvp = 1u;
   j.topo = topo;
   j.w = OPT_RT_W;
   j.h = OPT_RT_H;
   j.layers = 1u;
   j.draws = draws1;
   j.ndraws = 1;
   j.read = read1;
   j.nread = 1u;
   j.diag_phase = "directed clip distance";
   snprintf(step, sizeof(step), "%s run", name);
   g_step = step;
   run = opt_run_pair(name, dut, ref, &j, exp, 0, det, sizeof(det));
   if (run == 0) {
      test_pass(name, pass_detail);
   } else {
      test_fail(name, det);
   }
}

/* FXC 的 hs_5_0 与 ds_5_0 只接受 SV_ClipDistance0。把这一组排在位置与两个普通 varying
 * 之后，钉住控制点输入、输出与隐式直通把非零 D3D 寄存器号误作 TGSI 语义下标的问题。 */
#define OPT_HLSL_TESS_CP                                                                                         \
   "struct CPT { float3 pos : POSITION; float4 a : COLOR0; float4 b : COLOR1;"                                    \
   " float4 clip0 : SV_ClipDistance0; };\n"                                                                        \
   "struct HPT { float edges[3] : SV_TessFactor; float inside : SV_InsideTessFactor; };\n"                        \
   "CPT opt_vs_cp(uint vid : SV_VertexID) {\n"                                                                   \
   "  float2 v = float2(vid == 1u ? 3.0f : -1.0f, vid == 2u ? 3.0f : -1.0f);\n"                                 \
   "  CPT o;\n"                                                                                                   \
   "  o.pos = float3(v, 0.0f);\n"                                                                                 \
   "  o.a = opt_a;\n"                                                                                             \
   "  o.b = opt_b;\n"                                                                                             \
   "  o.clip0 = float4(opt_clip(v), 1.0f, 1.0f);\n"                                                               \
   ""                                                                                    \
   "  return o;\n"                                                                                                \
   "}\n"                                                                                                          \
   "[domain(\"tri\")]\n"                                                                                          \
   "[partitioning(\"integer\")]\n"                                                                                \
   "[outputtopology(\"triangle_cw\")]\n"                                                                          \
   "[outputcontrolpoints(3)]\n"                                                                                   \
   "[patchconstantfunc(\"opt_hs_patch_cp\")]\n"                                                                  \
   "CPT opt_hs_cp(InputPatch<CPT, 3> p, uint i : SV_OutputControlPointID) { return p[i]; }\n"                   \
   "HPT opt_hs_patch_cp(InputPatch<CPT, 3> p) {\n"                                                               \
   "  HPT o;\n"                                                                                                   \
   "  o.edges[0] = 1.0f; o.edges[1] = 1.0f; o.edges[2] = 1.0f; o.inside = 1.0f;\n"                              \
   "  return o;\n"                                                                                                \
   "}\n"                                                                                                          \
   "struct DOT { float4 pos : SV_Position; float4 a : COLOR0; float4 b : COLOR1;"                                 \
   " float4 clip0 : SV_ClipDistance0; };\n"                                                                        \
   "[domain(\"tri\")]\n"                                                                                          \
   "DOT opt_ds_cp(HPT pc, float3 dl : SV_DomainLocation, const OutputPatch<CPT, 3> p) {\n"                      \
   "  DOT o;\n"                                                                                                   \
   "  o.pos = float4(p[0].pos * dl.x + p[1].pos * dl.y + p[2].pos * dl.z, 1.0f);\n"                              \
   "  o.a = opt_a;\n"                                                                                             \
   "  o.b = opt_b;\n"                                                                                             \
   "  o.clip0 = p[0].clip0 * dl.x + p[1].clip0 * dl.y + p[2].clip0 * dl.z;\n"                                      \
   ""                                         \
   "  return o;\n"                                                                                                \
   "}\n"

static void
t_opt_clip_tess_cp(pdev_t *dut, pdev_t *ref)
{
   ID3DBlob *vs = NULL, *hs = NULL, *ds = NULL, *ps = NULL;
   uint8_t exp[OPT_RT_BYTES];

   g_step = "opt_clip_tess_cp compile";
   vs = compile_hlsl(OPT_HLSL_VPIDX_AB OPT_HLSL_CLIP OPT_HLSL_TESS_CP, "opt_vs_cp", "vs_5_0");
   hs = compile_hlsl(OPT_HLSL_VPIDX_AB OPT_HLSL_CLIP OPT_HLSL_TESS_CP, "opt_hs_cp", "hs_5_0");
   ds = compile_hlsl(OPT_HLSL_VPIDX_AB OPT_HLSL_CLIP OPT_HLSL_TESS_CP, "opt_ds_cp", "ds_5_0");
   ps = compile_hlsl(OPT_HLSL_PS_AB, "opt_ps_ab", "ps_5_0");
   if (!vs || !hs || !ds || !ps) {
      test_skip("opt_clip_tess_cp", "no D3DCompile / shader compile failed, see line above");
      goto done;
   }

   opt_clear_pixels(exp, OPT_RT_W * OPT_RT_H);
   opt_fill_rgb(exp, OPT_RT_W, OPT_RT_H, OPT_CLIP_EDGE, OPT_CLIP_EDGE, OPT_RT_W, OPT_RT_H, OPT_VPIDX_R,
                OPT_VPIDX_G, OPT_VPIDX_B);
   opt_clip_case("opt_clip_tess_cp", dut, ref, vs, hs, ds, ps,
                 D3D11_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST, exp,
                 "VS writes SV_ClipDistance0 after generic outputs, HS passes it through control points,"
                 " DS interpolates and writes it, left/top edges are clipped, 256 pixels match, tolerance 1");
done:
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
}

/* 完整接口类型保留上游的寄存器布局；指令只读取第二裁剪寄存器，不读 c0 与普通 varying。 */
#define OPT_HLSL_PS_CLIPREAD1                                                                                     \
   "float4 opt_ps_clipread1(V i) : SV_Target {\n"                                                                 \
   "  return float4(i.c1.x, i.c1.y, 120.0 / 255.0, 1.0f);\n"                                                      \
   "}\n"

static void
t_opt_clip_psread1(pdev_t *dut, pdev_t *ref)
{
   ID3DBlob *vs = NULL, *ps = NULL;
   uint8_t exp[OPT_RT_BYTES];

   g_step = "opt_clip_psread1 compile";
   vs = compile_hlsl(OPT_HLSL_VPIDX_AB OPT_HLSL_CLIPREAD, "opt_vs_clipread", "vs_5_0");
   ps = compile_hlsl(OPT_HLSL_VPIDX_AB OPT_HLSL_CLIPREAD OPT_HLSL_PS_CLIPREAD1, "opt_ps_clipread1", "ps_5_0");
   if (!vs || !ps) {
      test_skip("opt_clip_psread1", "no D3DCompile / shader compile failed, see line above");
      goto done;
   }

   opt_clear_pixels(exp, OPT_RT_W * OPT_RT_H);
   opt_fill_rgb(exp, OPT_RT_W, OPT_RT_H, 0u, 0u, OPT_RT_W, OPT_RT_H, 200u, 220u, OPT_CLIPREAD_B);
   opt_clip_case("opt_clip_psread1", dut, ref, vs, NULL, NULL, ps, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST, exp,
                 "PS reads only SV_ClipDistance1 from the full upstream interface and outputs (c1.x,c1.y,120/255),"
                 " 256 pixels match expected and reference, tolerance 1");
done:
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
}

/* 像素着色器的输入签名只含上游距离寄存器中的一部分。上游是 opt_vs_clipread（o0 位置、o1 COLOR0、
 * o2 SV_ClipDistance0、o3.xy SV_ClipDistance1）。两种像素着色器：
 *   hole：v2 放一个上游没有的普通输入 TEXCOORD7，SV_ClipDistance1 排在 v3.xy，与上游 o3 同一寄存器，
 *         输入签名里没有 SV_ClipDistance0；
 *   pack：只声明位置与 SV_ClipDistance1，fxc 把它排在 v1.xy，上游 o1 是普通 varying COLOR0。
 * 功能规范 4.4.3.2 节：阶段之间按寄存器号直接对接（o3 写的值就是下一阶段 v3 读到的值），下一阶段可以只声明
 * 一部分元素与分量。期望图按寄存器对接求：hole 读到上游 SV_ClipDistance1 的 (200,220)，pack 读到上游
 * COLOR0 的 x、y，即 (64,128)；蓝色都是 120。画面是 16×16 的离屏渲染目标，不显示。 */
#define OPT_HLSL_PS_CLIPREAD1_HOLE                                                                                \
   "struct VH { float4 pos : SV_Position; float4 a : COLOR0; float4 pad : TEXCOORD7;"                              \
   " float2 c1 : SV_ClipDistance1; };\n"                                                                          \
   "float4 opt_ps_clipread1_hole(VH i) : SV_Target {\n"                                                           \
   "  return float4(i.c1.x, i.c1.y, 120.0 / 255.0, 1.0f);\n"                                                      \
   "}\n"
#define OPT_HLSL_PS_CLIPREAD1_PACK                                                                                \
   "struct VP { float4 pos : SV_Position; float2 c1 : SV_ClipDistance1; };\n"                                     \
   "float4 opt_ps_clipread1_pack(VP i) : SV_Target {\n"                                                           \
   "  return float4(i.c1.x, i.c1.y, 120.0 / 255.0, 1.0f);\n"                                                      \
   "}\n"

static void
t_opt_clip_ps_partial(pdev_t *dut, pdev_t *ref)
{
   static const struct {
      const char *name;
      const char *src;
      const char *entry;
      unsigned r, g;
   } cases[2] = {
      { "opt_clip_ps_partial hole", OPT_HLSL_PS_CLIPREAD1_HOLE, "opt_ps_clipread1_hole", 200u, 220u },
      { "opt_clip_ps_partial pack", OPT_HLSL_PS_CLIPREAD1_PACK, "opt_ps_clipread1_pack", 64u, 128u },
   };
   static const D3D11_VIEWPORT vp1 = { 0.0f, 0.0f, (float)OPT_RT_W, (float)OPT_RT_H, 0.0f, 1.0f };
   static const unsigned read1[1] = { 0u };
   static const opt_draw_t draws1[1] = { { 1u, 0u } };
   ID3DBlob *vs = NULL;
   uint8_t exp[OPT_RT_BYTES];
   char det[320] = "";
   int worst = 0;

   g_step = "opt_clip_ps_partial compile";
   vs = compile_hlsl(OPT_HLSL_VPIDX_AB OPT_HLSL_CLIPREAD, "opt_vs_clipread", "vs_5_0");
   if (!vs) {
      test_skip("opt_clip_ps_partial", "no D3DCompile / shader compile failed, see line above");
      return;
   }
   for (unsigned i = 0; i < 2 && worst == 0; i++) {
      ID3DBlob *ps = compile_hlsl(cases[i].src, cases[i].entry, "ps_5_0");
      opt_draw_job_t j;
      char step[96];

      if (!ps) {
         snprintf(det, sizeof(det), "%s: shader compile failed, see line above", cases[i].name);
         worst = 2;
         break;
      }
      opt_clear_pixels(exp, OPT_RT_W * OPT_RT_H);
      opt_fill_rgb(exp, OPT_RT_W, OPT_RT_H, 0u, 0u, OPT_RT_W, OPT_RT_H, cases[i].r, cases[i].g, OPT_CLIPREAD_B);
      memset(&j, 0, sizeof(j));
      j.vs = vs;
      j.ps = ps;
      j.vp = &vp1;
      j.nvp = 1u;
      j.topo = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
      j.w = OPT_RT_W;
      j.h = OPT_RT_H;
      j.layers = 1u;
      j.draws = draws1;
      j.ndraws = 1;
      j.read = read1;
      j.nread = 1u;
      j.diag_phase = cases[i].name;
      snprintf(step, sizeof(step), "%s run", cases[i].name);
      g_step = step;
      worst = opt_run_pair(cases[i].name, dut, ref, &j, exp, 0, det, sizeof(det));
      ps->lpVtbl->Release(ps);
   }
   vs->lpVtbl->Release(vs);
   if (worst == 0) {
      test_pass("opt_clip_ps_partial", "PS input signatures holding only SV_ClipDistance1 read by register:"
                                       " v3 after a TEXCOORD7 hole reads o3 (200,220), v1 reads o1 COLOR0"
                                       " (64,128), 256 pixels each match expected and reference, tolerance 1");
   } else if (worst == 2) {
      test_skip("opt_clip_ps_partial", det);
   } else {
      test_fail("opt_clip_ps_partial", det);
   }
}

/* 几何着色器读上游的裁剪距离。上游是 opt_vs_clipread（o0 位置、o1 COLOR0、o2 SV_ClipDistance0、
 * o3.xy SV_ClipDistance1）。三种几何着色器，都按三个输入顶点原样发出三角形，把读到的值写进 COLOR0，
 * 像素着色器输出 COLOR0：
 *   full：输入签名就是上游接口（V），读 c1.x、c1.y 与 c0.z；
 *   hole：v2 放一个上游没有的普通输入 TEXCOORD7，SV_ClipDistance1 排在 v3.xy，输入签名里没有
 *         SV_ClipDistance0；
 *   pack：只声明位置与 SV_ClipDistance1，fxc 把它排在 v1.xy，上游 o1 是普通 varying COLOR0。
 * 期望图按功能规范 4.4.3.2 节的寄存器对接求：full 是 (200,220,120)，hole 读到上游 o3 的 (200,220)，
 * pack 读到上游 COLOR0 的 x、y，即 (64,128)；后两种的蓝色是常量 120。画面是 16×16 的离屏渲染目标，
 * 不显示。 */
#define OPT_HLSL_GS_CLIPREAD                                                                                      \
   "struct GCO { float4 pos : SV_Position; float4 col : COLOR0; };\n"                                             \
   "struct GCH { float4 pos : SV_Position; float4 a : COLOR0; float4 pad : TEXCOORD7;"                             \
   " float2 c1 : SV_ClipDistance1; };\n"                                                                          \
   "struct GCP { float4 pos : SV_Position; float2 c1 : SV_ClipDistance1; };\n"                                    \
   "[maxvertexcount(3)]\n"                                                                                        \
   "void opt_gs_clipread_full(triangle V i[3], inout TriangleStream<GCO> s) {\n"                                  \
   "  for (uint k = 0u; k < 3u; k++) {\n"                                                                         \
   "    GCO o; o.pos = i[k].pos; o.col = float4(i[k].c1.x, i[k].c1.y, i[k].c0.z, 1.0f); s.Append(o);\n"           \
   "  }\n"                                                                                                        \
   "}\n"                                                                                                          \
   "[maxvertexcount(3)]\n"                                                                                        \
   "void opt_gs_clipread_hole(triangle GCH i[3], inout TriangleStream<GCO> s) {\n"                                \
   "  for (uint k = 0u; k < 3u; k++) {\n"                                                                         \
   "    GCO o; o.pos = i[k].pos; o.col = float4(i[k].c1.x, i[k].c1.y, 120.0 / 255.0, 1.0f); s.Append(o);\n"       \
   "  }\n"                                                                                                        \
   "}\n"                                                                                                          \
   "[maxvertexcount(3)]\n"                                                                                        \
   "void opt_gs_clipread_pack(triangle GCP i[3], inout TriangleStream<GCO> s) {\n"                                \
   "  for (uint k = 0u; k < 3u; k++) {\n"                                                                         \
   "    GCO o; o.pos = i[k].pos; o.col = float4(i[k].c1.x, i[k].c1.y, 120.0 / 255.0, 1.0f); s.Append(o);\n"       \
   "  }\n"                                                                                                        \
   "}\n"                                                                                                          \
   "float4 opt_ps_clipread_col(GCO i) : SV_Target { return i.col; }\n"

static void
t_opt_clip_gs_read(pdev_t *dut, pdev_t *ref)
{
   static const struct {
      const char *name;
      const char *entry;
      unsigned r, g;
   } cases[3] = {
      { "opt_clip_gs_read full", "opt_gs_clipread_full", 200u, 220u },
      { "opt_clip_gs_read hole", "opt_gs_clipread_hole", 200u, 220u },
      { "opt_clip_gs_read pack", "opt_gs_clipread_pack", 64u, 128u },
   };
   static const D3D11_VIEWPORT vp1 = { 0.0f, 0.0f, (float)OPT_RT_W, (float)OPT_RT_H, 0.0f, 1.0f };
   static const unsigned read1[1] = { 0u };
   static const opt_draw_t draws1[1] = { { 1u, 0u } };
   ID3DBlob *vs = NULL, *ps = NULL;
   uint8_t exp[OPT_RT_BYTES];
   char det[320] = "";
   int worst = 0;

   g_step = "opt_clip_gs_read compile";
   vs = compile_hlsl(OPT_HLSL_VPIDX_AB OPT_HLSL_CLIPREAD, "opt_vs_clipread", "vs_5_0");
   ps = compile_hlsl(OPT_HLSL_VPIDX_AB OPT_HLSL_CLIPREAD OPT_HLSL_GS_CLIPREAD, "opt_ps_clipread_col", "ps_5_0");
   if (!vs || !ps) {
      test_skip("opt_clip_gs_read", "no D3DCompile / shader compile failed, see line above");
      goto done;
   }
   for (unsigned i = 0; i < 3 && worst == 0; i++) {
      ID3DBlob *gs = compile_hlsl(OPT_HLSL_VPIDX_AB OPT_HLSL_CLIPREAD OPT_HLSL_GS_CLIPREAD, cases[i].entry, "gs_5_0");
      opt_draw_job_t j;
      char step[96];

      if (!gs) {
         snprintf(det, sizeof(det), "%s: shader compile failed, see line above", cases[i].name);
         worst = 2;
         break;
      }
      opt_clear_pixels(exp, OPT_RT_W * OPT_RT_H);
      opt_fill_rgb(exp, OPT_RT_W, OPT_RT_H, 0u, 0u, OPT_RT_W, OPT_RT_H, cases[i].r, cases[i].g, OPT_CLIPREAD_B);
      memset(&j, 0, sizeof(j));
      j.vs = vs;
      j.gs = gs;
      j.ps = ps;
      j.vp = &vp1;
      j.nvp = 1u;
      j.topo = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
      j.w = OPT_RT_W;
      j.h = OPT_RT_H;
      j.layers = 1u;
      j.draws = draws1;
      j.ndraws = 1;
      j.read = read1;
      j.nread = 1u;
      j.diag_phase = cases[i].name;
      snprintf(step, sizeof(step), "%s run", cases[i].name);
      g_step = step;
      worst = opt_run_pair(cases[i].name, dut, ref, &j, exp, 0, det, sizeof(det));
      gs->lpVtbl->Release(gs);
   }
   if (worst == 0) {
      test_pass("opt_clip_gs_read", "GS reads upstream SV_ClipDistance by register: full interface (200,220,120),"
                                    " v3 after a TEXCOORD7 hole reads o3 (200,220), v1 reads o1 COLOR0 (64,128),"
                                    " 256 pixels each match expected and reference, tolerance 1");
   } else if (worst == 2) {
      test_skip("opt_clip_gs_read", det);
   } else {
      test_fail("opt_clip_gs_read", det);
   }
done:
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
}

/* 没有设备时整组记 SKIP（原因由框架给出）。 */
static void
opt_skip_all(const char *why)
{
   if (probe_only_runs("opt_caps")) {
      test_skip("opt_caps", why);
   }
   if (probe_only_runs("opt_map_buf")) {
      test_skip("opt_map_buf", why);
   }
   if (probe_only_runs("opt_map_tex")) {
      test_skip("opt_map_tex", why);
   }
   if (probe_only_runs("opt_sref")) {
      test_skip("opt_sref", why);
   }
   if (probe_only_runs("opt_tuav_set")) {
      test_skip("opt_tuav_set", why);
   }
   if (probe_only_runs("opt_tuav_opt")) {
      test_skip("opt_tuav_opt", why);
   }
   if (probe_only_runs("opt_vpidx_one")) {
      test_skip("opt_vpidx_one", why);
   }
   if (probe_only_runs("opt_rtidx_psread")) {
      test_skip("opt_rtidx_psread", why);
   }
   if (probe_only_runs("opt_clipdist")) {
      test_skip("opt_clipdist", why);
   }
   if (probe_only_runs("opt_vp16")) {
      test_skip("opt_vp16", why);
   }
   if (probe_only_runs("opt_rtidx_gs")) {
      test_skip("opt_rtidx_gs", why);
   }
   if (probe_only_runs("opt_rtidx_ir")) {
      test_skip("opt_rtidx_ir", why);
   }
   if (probe_only_runs("opt_rtidx_cube")) {
      test_skip("opt_rtidx_cube", why);
   }
   if (probe_only_runs("opt_vprt_vs")) {
      test_skip("opt_vprt_vs", why);
   }
   if (probe_only_runs("opt_vprt_ds")) {
      test_skip("opt_vprt_ds", why);
   }
   if (probe_only_runs("opt_vp16_ds")) {
      test_skip("opt_vp16_ds", why);
   }
   if (probe_only_runs("opt_vprt_oor")) {
      test_skip("opt_vprt_oor", why);
   }
   if (probe_only_runs("opt_culldist")) {
      test_skip("opt_culldist", why);
   }
   if (probe_only_runs("opt_clip_psread")) {
      test_skip("opt_clip_psread", why);
   }
   if (probe_only_runs("opt_clip_tess_cp")) {
      test_skip("opt_clip_tess_cp", why);
   }
   if (probe_only_runs("opt_clip_psread1")) {
      test_skip("opt_clip_psread1", why);
   }
   if (probe_only_runs("opt_clip_ps_partial")) {
      test_skip("opt_clip_ps_partial", why);
   }
   if (probe_only_runs("opt_clip_gs_read")) {
      test_skip("opt_clip_gs_read", why);
   }
   if (probe_only_runs("opt_vp_unset")) {
      test_skip("opt_vp_unset", why);
   }
}

/* 一项测试使设备移除后，其后各项改在新建的设备上运行，各项的结果互不掩盖。
 *
 * 新设备与开头的设备同一适配器、同一等级、同一建法（create_dut_device 与
 * create_ref_device）。被测设备的适配器在开头从被测设备取得：设备移除之后再取不一定
 * 成功。开头的设备与上下文由 main 释放；这里只释放自己新建的，整组结束时把开头的
 * 那一份换回 pdev_t。 */
typedef struct {
   pdev_t orig;       /* main 建的设备 */
   IDXGIAdapter1 *ad; /* 被测设备的适配器；-swdll 时 create_dut_device 不用它 */
   int is_ref;
   const char *side;
} opt_dev_keeper_t;

static IDXGIAdapter1 *
opt_dev_adapter(ID3D11Device *dev)
{
   IDXGIDevice *dxgi = NULL;
   IDXGIAdapter *ad = NULL;
   IDXGIAdapter1 *ad1 = NULL;
   if (FAILED(dev->lpVtbl->QueryInterface(dev, &IID_IDXGIDevice, (void **)&dxgi))) {
      return NULL;
   }
   if (SUCCEEDED(dxgi->lpVtbl->GetAdapter(dxgi, &ad))) {
      if (FAILED(ad->lpVtbl->QueryInterface(ad, &IID_IDXGIAdapter1, (void **)&ad1))) {
         ad1 = NULL;
      }
      ad->lpVtbl->Release(ad);
   }
   dxgi->lpVtbl->Release(dxgi);
   return ad1;
}

static void
opt_dev_keeper_init(opt_dev_keeper_t *k, pdev_t *d, int is_ref)
{
   k->orig = *d;
   k->is_ref = is_ref;
   k->side = is_ref ? "ref" : "dut";
   k->ad = (is_ref || g_swmod != NULL) ? NULL : opt_dev_adapter(d->dev);
}

/* 释放本组新建的那一份设备（开头的那一份不动）。 */
static void
opt_dev_drop_renewed(opt_dev_keeper_t *k, pdev_t *d)
{
   if (d->dev == k->orig.dev) {
      return;
   }
   d->ctx->lpVtbl->Release(d->ctx);
   d->dev->lpVtbl->Release(d->dev);
   *d = k->orig;
}

/* 换一个新设备。fresh 为 0 时只在 item 这一项之后设备已移除时换；新设备建不出来时写原因，其后各项仍在
 * 已移除的设备上运行（各自报 0x887a0005）。fresh 为 1 时在 item 这一项之前无条件换（这一项要从没设过
 * 状态的设备开始），换成功不打行；新设备建不出来时写原因，这一项仍在换设备之前的设备上运行。 */
static void
opt_dev_renew(opt_dev_keeper_t *k, pdev_t *d, const char *item, int fresh)
{
   HRESULT why = d->dev->lpVtbl->GetDeviceRemovedReason(d->dev);
   if (why == S_OK && !fresh) {
      return;
   }
   ID3D11Device *ndev = NULL;
   ID3D11DeviceContext *nctx = NULL;
   D3D_FEATURE_LEVEL got = 0;
   HRESULT hr = k->is_ref ? create_ref_device(g_fl_req, &ndev, &got, &nctx)
                          : create_dut_device(k->ad, g_fl_req, &ndev, &got, &nctx);
   if (FAILED(hr) || ndev == NULL || nctx == NULL || got != g_fl_req) {
      if (fresh) {
         printf("    opt_device %s: new %s device before %s failed hr=0x%08lx fl=0x%x adapter=%s, %s runs on the"
                " current device\n",
                k->side, k->side, item, (unsigned long)hr, (unsigned)got,
                k->is_ref || g_swmod != NULL ? "n/a" : (k->ad != NULL ? "kept" : "none"), item);
      } else {
         printf("    opt_device %s removed after %s (GetDeviceRemovedReason=0x%08lx); new %s device failed "
                "hr=0x%08lx fl=0x%x adapter=%s, later items stay on the removed device\n",
                k->side, item, (unsigned long)why, k->side, (unsigned long)hr, (unsigned)got,
                k->is_ref || g_swmod != NULL ? "n/a" : (k->ad != NULL ? "kept" : "none"));
      }
      if (nctx) {
         nctx->lpVtbl->Release(nctx);
      }
      if (ndev) {
         ndev->lpVtbl->Release(ndev);
      }
      return;
   }
   if (!fresh) {
      printf("    opt_device %s removed after %s (GetDeviceRemovedReason=0x%08lx); later items run on a new %s"
             " device\n",
             k->side, item, (unsigned long)why, k->side);
   }
   opt_dev_drop_renewed(k, d);
   d->dev = ndev;
   d->ctx = nctx;
}

static void
opt_dev_after(opt_dev_keeper_t *kd, pdev_t *dut, opt_dev_keeper_t *kr, pdev_t *ref, const char *after)
{
   opt_dev_renew(kd, dut, after, 0);
   opt_dev_renew(kr, ref, after, 0);
}

/* before 这一项在一对新设备上运行（见 opt_dev_renew 的 fresh）。 */
static void
opt_dev_fresh(opt_dev_keeper_t *kd, pdev_t *dut, opt_dev_keeper_t *kr, pdev_t *ref, const char *before)
{
   opt_dev_renew(kd, dut, before, 1);
   opt_dev_renew(kr, ref, before, 1);
}

static void
t_opt_all(pdev_t *dut, pdev_t *ref)
{
   static const char *const names[24] = { "opt_caps",       "opt_map_buf",      "opt_map_tex",
                                          "opt_sref",       "opt_tuav_set",     "opt_tuav_opt",
                                          "opt_vpidx_one",  "opt_rtidx_psread", "opt_clipdist",
                                          "opt_vp16",       "opt_rtidx_gs",     "opt_rtidx_ir",
                                          "opt_rtidx_cube", "opt_vprt_vs",      "opt_vprt_ds",
                                          "opt_vp16_ds",    "opt_vprt_oor",     "opt_culldist",
                                          "opt_clip_psread", "opt_clip_tess_cp", "opt_clip_psread1",
                                          "opt_clip_ps_partial", "opt_clip_gs_read", "opt_vp_unset" };
   if (!probe_only_any(names, 24)) {
      return;
   }
   opt_dev_keeper_t kd, kr;
   opt_dev_keeper_init(&kd, dut, 0);
   opt_dev_keeper_init(&kr, ref, 1);
   if (probe_only_runs("opt_caps")) {
      t_opt_caps(dut, ref);
      opt_dev_after(&kd, dut, &kr, ref, "opt_caps");
   }
   if (probe_only_runs("opt_map_buf")) {
      t_opt_map_buf(dut, ref);
      opt_dev_after(&kd, dut, &kr, ref, "opt_map_buf");
   }
   if (probe_only_runs("opt_map_tex")) {
      t_opt_map_tex(dut, ref);
      opt_dev_after(&kd, dut, &kr, ref, "opt_map_tex");
   }
   if (probe_only_runs("opt_sref")) {
      t_opt_sref(dut, ref);
      opt_dev_after(&kd, dut, &kr, ref, "opt_sref");
   }
   if (probe_only_runs("opt_tuav_set")) {
      t_opt_tuav_set(dut, ref);
      opt_dev_after(&kd, dut, &kr, ref, "opt_tuav_set");
   }
   if (probe_only_runs("opt_tuav_opt")) {
      t_opt_tuav_opt(dut, ref);
      opt_dev_after(&kd, dut, &kr, ref, "opt_tuav_opt");
   }
   /* 这三项排在 opt_vp16 之前：panfrost 的活动视口个数只增不减，画过 16 个视口之后同一设备上的
    * 绘制都按多视口的着色器变体编，排在后面时整组运行覆盖不到单视口的路径。opt_clipdist 自己的
    * 后三遍设 16 个视口，所以排在单视口的两项之后。 */
   if (probe_only_runs("opt_vpidx_one")) {
      t_opt_vpidx_one(dut, ref);
      opt_dev_after(&kd, dut, &kr, ref, "opt_vpidx_one");
   }
   if (probe_only_runs("opt_rtidx_psread")) {
      t_opt_rtidx_psread(dut, ref);
      opt_dev_after(&kd, dut, &kr, ref, "opt_rtidx_psread");
   }
   if (probe_only_runs("opt_clipdist")) {
      t_opt_clipdist(dut, ref);
      opt_dev_after(&kd, dut, &kr, ref, "opt_clipdist");
   }
   if (probe_only_runs("opt_vp16")) {
      t_opt_vp16(dut, ref);
      opt_dev_after(&kd, dut, &kr, ref, "opt_vp16");
   }
   if (probe_only_runs("opt_rtidx_gs")) {
      t_opt_rtidx_gs(dut, ref);
      opt_dev_after(&kd, dut, &kr, ref, "opt_rtidx_gs");
   }
   if (probe_only_runs("opt_rtidx_ir")) {
      t_opt_rtidx_ir(dut, ref);
      opt_dev_after(&kd, dut, &kr, ref, "opt_rtidx_ir");
   }
   if (probe_only_runs("opt_rtidx_cube")) {
      t_opt_rtidx_cube(dut, ref);
      opt_dev_after(&kd, dut, &kr, ref, "opt_rtidx_cube");
   }
   if (probe_only_runs("opt_vprt_vs")) {
      t_opt_vprt_vs(dut, ref);
      opt_dev_after(&kd, dut, &kr, ref, "opt_vprt_vs");
   }
   if (probe_only_runs("opt_vprt_ds")) {
      t_opt_vprt_ds(dut, ref);
      opt_dev_after(&kd, dut, &kr, ref, "opt_vprt_ds");
   }
   if (probe_only_runs("opt_vp16_ds")) {
      t_opt_vp16_ds(dut, ref);
      opt_dev_after(&kd, dut, &kr, ref, "opt_vp16_ds");
   }
   if (probe_only_runs("opt_vprt_oor")) {
      t_opt_vprt_oor(dut, ref);
      opt_dev_after(&kd, dut, &kr, ref, "opt_vprt_oor");
   }
   if (probe_only_runs("opt_culldist")) {
      t_opt_culldist(dut, ref);
      opt_dev_after(&kd, dut, &kr, ref, "opt_culldist");
   }
   if (probe_only_runs("opt_clip_psread")) {
      t_opt_clip_psread(dut, ref);
      opt_dev_after(&kd, dut, &kr, ref, "opt_clip_psread");
   }
   if (probe_only_runs("opt_clip_tess_cp")) {
      t_opt_clip_tess_cp(dut, ref);
      opt_dev_after(&kd, dut, &kr, ref, "opt_clip_tess_cp");
   }
   if (probe_only_runs("opt_clip_psread1")) {
      t_opt_clip_psread1(dut, ref);
      opt_dev_after(&kd, dut, &kr, ref, "opt_clip_psread1");
   }
   if (probe_only_runs("opt_clip_ps_partial")) {
      t_opt_clip_ps_partial(dut, ref);
      opt_dev_after(&kd, dut, &kr, ref, "opt_clip_ps_partial");
   }
   if (probe_only_runs("opt_clip_gs_read")) {
      t_opt_clip_gs_read(dut, ref);
      opt_dev_after(&kd, dut, &kr, ref, "opt_clip_gs_read");
   }
   /* opt_vp_unset 要从没设过多于 4 个视口的设备开始：前面的项设过 16 个视口之后，运行时在只设 4 个时把
    * 4～15 号槽清成 0，测不到"没设过"的槽。新设备只给这一项用，它排在最后。 */
   if (probe_only_runs("opt_vp_unset")) {
      opt_dev_fresh(&kd, dut, &kr, ref, "opt_vp_unset");
      t_opt_vp_unset(dut, ref);
   }
   opt_dev_drop_renewed(&kd, dut);
   opt_dev_drop_renewed(&kr, ref);
   if (kd.ad) {
      kd.ad->lpVtbl->Release(kd.ad);
   }
}

#endif /* FL11PROBE_OPT_H */
