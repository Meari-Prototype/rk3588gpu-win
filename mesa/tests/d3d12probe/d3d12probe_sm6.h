/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_sm6.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-TEST-P12X
 *
 * d3d12probe 的 -sm6 组（文档 docs\d3d12\testing\probe-12x\）。
 *
 * 本文件由 d3d12probe.c 在共用的小工具与 -pso、-compute 两组之后包含一次，不单独编译。
 * 用那里的判定（d12p_test）、设备的公共运行器（d12p_run_group）、缓冲（d12p_buffer_create）、
 * 描述符堆（d12p_bind_*）、命令对象（d12p_compute_pass_*）与管线状态的建立（d12p_pso_*）。
 *
 * 每组的第一行由 gate 打印，内容是设备回答的最高着色器模型与相关的几项能力：
 *   D12P-SM6 a<n> highest=6_x wave_ops=.. lanes=<min>..<max> native16=.. binding_tier=..
 *               int64_atomic_groupshared=.. int64_atomic_typed=..
 *               adv_tex=.. writeable_msaa=.. cmp_grad_bias=.. bary=.. ext_cmd_info=..
 *               sm_hr=.. opt0_hr=.. opt1_hr=.. opt4_hr=.. opt9_hr=.. opt14_hr=.. opt21_hr=..
 * 最高着色器模型取 CheckFeatureSupport 的 D3D12_FEATURE_SHADER_MODEL：输入给运行时认识的
 * 最高一档（D3D_HIGHEST_SHADER_MODEL），运行时不认识这一档时回 E_INVALIDARG，因此按返回值
 * 逐档往下试，取第一次成功时的写回值。
 *
 * 子测试，每项一行 TEST，组末一行 RESULT（由 main 打印）：
 *   sm6_wave_match        6.5  WaveMatch 的 128 位分组掩码，每个线程四个双字。
 *   sm6_wave_multiprefix  6.5  WaveMultiPrefixSum 在 WaveMatch 分出的组内的前缀和。
 *   sm6_fp16              6.2  native 16 位类型的乘减，每一项的高低两个 16 位都比。
 *   sm6_denorm            6.2  FP32 冲零与保留、FP16 保留；两份 cs_6_2 着色器各一轮。
 *   sm6_dot4add           6.4  dot4add_u8packed 的四个字节乘加。
 *   sm6_int64_atomic      6.6  原始缓冲上的 64 位整数加与比较交换。
 *   sm6_wavesize16        6.6  [WaveSize(16)] 的波宽与波内下标。
 *   sm66_deriv_1d         6.6  一维四元组（四个连续通道）上的细导数与粗导数。
 *   sm66_deriv_2d         6.6  二维 2x2 四元组上的细导数与粗导数。
 *   sm66_calc_lod         6.6  计算着色器里 CalculateLevelOfDetail 与隐式 LOD 的 Sample。
 *   sm66_pack             6.6  pack_u8、pack_s8、pack_clamp_u8、pack_clamp_s8 与两个解包。
 *   sm66_helper_cs        6.6  计算着色器里 IsHelperLane() 对每个线程都为假。
 *   sm66_int64_heap       6.6  描述符表里的缓冲（不是根描述符）上的 64 位整数原子。
 *   sm67_quad_vote        6.7  QuadAny 与 QuadAll 在四元组内的 64 位掩码。
 *   sm67_helper_ps        6.7  像素着色器里含辅助线程与不含辅助线程的波操作。
 *   sm67_cmp_level        6.7  SampleCmpLevel 在三个 LOD 上的比较结果。
 *   sm67_raw_gather       6.7  GatherRaw 取 2x2 的四个 32 位整数。
 *   sm67_prog_offset      6.7  Load 的变量偏移只取低 4 位。
 *   sm67_int_sample       6.7  整数采样与整数边框色。
 *   sm67_msaa_uav         6.7  4 倍多重采样纹理的写、整数原子与 Texture2DMS 的 Load。
 *   sm68_cmp              6.8  SampleCmpGrad 与 SampleCmpBias 的 LOD。
 *   sm68_start_vertex     6.8  SV_StartVertexLocation 与 SV_StartInstanceLocation。
 *   sm61_bary             6.1  透视与非透视重心坐标在六个内部像素上的大小次序。
 *   sm61_attr_at_vertex   6.1  GetAttributeAtVertex 的三个顶点值与平直插值的首顶点值；
 *                              用重心坐标重建的浮点属性与普通插值之差。
 *   sm61_bary_strip       6.1  三角形带上两个三角形的顶点次序（GetAttributeAtVertex）。
 *   sm68_cmp_sampler_bias 6.8  比较采样与普通采样在采样器 MipLODBias = 1 下的级。
 *   sm67_raw_gather64     6.7  64 位原始 gather 的四个值（2x2 的 R32G32_UINT 纹素）。
 *   sm67_msaa_uav_rect    6.7  4 倍多重采样纹理的 UAV 上带矩形清除。
 *   bt3_unpopulated       层级 3  表里四个 UAV 与两个 CBV 只填第一项，cs_6_0 只读写这两项。
 *   bt3_heap_srv_uav      层级 3 + 6.6  资源堆里的 SRV 与 UAV 读后写。
 *   bt3_heap_sampler      层级 3 + 6.6  资源堆里的纹理与采样器堆里的点采样器。
 *   sm69_isspecial_f16    6.9  16 位输入的 isnan、isinf、isfinite、isnormal 四位。
 *   sm69_long_vector8     6.9  八分量浮点向量的逐元素乘 2 加 1。
 *   sm66_typed_i64_tex    6.6  R32G32_UINT 二维纹理上的 64 位整数加、取最大、或、异或。
 *   sm66_typed_i64_buf    6.6  R32G32_UINT 类型化缓冲上的同一组 64 位原子。
 *   sm66_typed_i64_cmpxchg 6.6  R32G32_UINT 二维纹理上的 64 位比较交换与返回的原值。
 *   sm60_wave_vs          6.0  顶点着色器里的波操作，位置、varying 与 UAV 三处一致。
 *   sm60_wave_ds          6.0  域着色器里的同一组波操作与同一判据。
 *   sm60_wave_gs          6.0  几何着色器里的同一组波操作与同一判据。
 *
 * 每一项先查最高着色器模型：低于该项的档位时打 SKIP 与 need/have
 * （TEST <名> SKIP reason=shader_model need=6_x have=6_y），不判定。bt3_* 三项先查绑定层级：
 * 设备回答的 ResourceBindingTier 低于 3 时打 SKIP
 * （TEST <名> SKIP reason=binding_tier tier=<读到的值>），不判定；层级查询失败记失败。
 * 6.7、6.8 的纹理项
 * 另查一位能力（OPTIONS14 的 AdvancedTextureOpsSupported 或
 * WriteableMSAATexturesSupported、OPTIONS21 的 SampleCmpGradientAndBiasSupported），
 * sm66_typed_i64_* 三项另查 OPTIONS9 的 AtomicInt64OnTypedResourceSupported，
 * sm60_wave_* 三项另查 OPTIONS1 的 WaveOps，
 * 为假时打 TEST <名> SKIP reason=cap field=<字段名> value=0，不判定；能力查询失败记失败。
 * 纹理项与图形项另要求适配器能到 11_0：核心级适配器上运行时拒绝采样器堆、RTV 堆与带
 * 采样器范围的根签名（纹理项）以及图形对象（图形项），打 SKIP 写 reason=core_level。
 * bt3_heap_sampler 用采样器堆，按同一判定打 reason=core_level。
 * 三个重心坐标的图形项另要 OPTIONS3 的 BarycentricsSupported，为假时打
 * SKIP reason=cap field=BarycentricsSupported value=0；64 位原始 gather 另要 OPTIONS9 的
 * Int64ShaderOps。其余各项建一条计算管线状态、派发一组、把写成的内容拷进回读缓冲，与按同一输入算出的
 * 期望逐项比对；第一处不符的下标、实测值与期望值写进 TEST 行的原因。波相关的两项按设备
 * 报的 WaveLaneCountMin 算期望（WARP 的波宽与本驱动不同）。
 * 图形项只画进 4x4 的离屏渲染目标、拷进回读缓冲比对，不建交换链、不呈现：
 * sm67_helper_ps 画点列表的一个点（落在像素 (0, 0)），sm68_start_vertex 画一个满屏三角形，
 * sm60_wave_* 三项每个调用画一个点（16 或 15 个点，每个点一个像素），sm61_bary 与
 * sm61_attr_at_vertex 画表 1 的三角形，sm61_bary_strip 画四个顶点的三角形带。
 * 屏幕上看不到任何画面。
 *
 * sm6_wavesize16 的着色器声明了波宽 16，D3D12 运行时按设备报出的
 * [WaveLaneCountMin, WaveLaneCountMax] 校验这个声明，区间外的在 CreateComputePipelineState
 * 上以 E_INVALIDARG 拒绝（HLSL_SM_6_6_WaveSize.md 的 Runtime Validation 与 Device Behavior
 * 两条）。因此档位够、但 16 不在设备报出的区间内时这一项打 SKIP
 * （TEST <名> SKIP reason=wave_size need=16 lanes=<min>..<max>），不建管线、不判定：设备的
 * 波宽没有这么宽，不是驱动的问题，也不该记失败。判定次序是档位在前、区间在后，开发板停在
 * 6.5 时先命中 reason=shader_model，电脑上的 WARP 报 4..4 才命中 reason=wave_size。
 *
 * 期望值都按同一输入用 C 算出，不手写结果：WaveMatch 的掩码按波宽与线程下标最低位铺位，
 * WaveMultiPrefixSum 按同组中排在之前的线程求和，FP16 按整数算出位模式，dot4add_u8packed
 * 逐字节相乘求和，64 位原子按派发线程数求和。sm6_denorm 的两行期望是这一项要核对的硬件
 * 事实本身（FP32 冲零与保留的差别、FP16 保留反规格化），照设计写在函数里。
 * sm66_typed_i64_* 三项的期望是按各自的运算规则用 64 位整数计算得到的终值表，规则写在
 * 三张表之前。
 *
 * sm66_deriv_1d 与 sm66_deriv_2d 的期望按同一四元组布局用 C 算出。一维四元组是通道
 * 4m～4m+3，4m、4m+1 是第一行、4m+2、4m+3 是第二行；二维四元组是 (2i,2j)、(2i+1,2j)、
 * (2i,2j+1)、(2i+1,2j+1)。细 x 取同一行相邻通道的差、细 y 取同一列相邻通道的差，
 * f 分别取 i*i 与 x*y+x*x。粗导数在四元组内取同一个值，取哪一行（列）由实现决定，
 * 因此只核对四个通道相等且等于本四元组某个细导数，另把两列之和与取行（列）的四元组数
 * 打印出来供开发板判读。
 *
 * sm66_calc_lod 用 64x64、7 级 R32_FLOAT 纹理，第 i 级全填 i，点采样；uv 取
 * (线程坐标 + 0.5) * S / 64，相邻线程的 uv 差 S/64，未截断的 LOD 是 log2(S)，截断到
 * [0, 6]，点采样的 Sample 取最近的整数级。三轮的 S 是 4、0.5、256，LOD 两项容差 1/256
 * （Mali 的 LOD 是定点数），Sample 精确。纹理放在 UMA 的自定义堆上经 WriteToSubresource
 * 写图样，与 tex_minlod 相同；不是 UMA 架构时这一项打 SKIP，没有写进图样的纹理可采。
 *
 * sm66_pack 的期望按打包函数的字节次序用 C 算出，输入与着色器的常量一致，两个解包都取
 * pack_clamp_s8 的结果 0x7f64ff80。sm66_int64_heap 的期望按 64 个线程求和算出：偏移 0 是
 * 64×2^32 加 0～63 之和，偏移 8 是 63 << 40。
 *
 * 不开窗口、不绘制、不提交呈现命令。
 */
#ifndef D12PROBE_SM6_H
#define D12PROBE_SM6_H

#include "d3d12probe_sm6_dxil.h"
/*
 * 6.7、6.8 的图形项用 -gfx 与 -draw 两组的辅助函数（建图形管线状态与根签名、上传
 * 缓冲、直接队列、视口与裁剪框）。这两组在 d3d12probe.c 里排在本文件之后；两个头各有
 * 包含守卫，这里先包含一次，后面的那次包含成为空操作。两个头不因这次包含改动。
 */
#include "d3d12probe_gfx.h"
#include "d3d12probe_draw.h"
#include <math.h> /* log2f、fabsf：sm66_calc_lod 的期望按 log2(S) 算出 */

/* 各项的工作组线程数与 hlsl\sm6_*.hlsl 的 numthreads 一致 */
#define D12P_SM6_THREADS 64u
/* sm6_int64_atomic 与 sm6_denorm 的预填：六个双字，也是这两项读回的长度 */
#define D12P_SM6_WORDS 6u
/* sm66_calc_lod 的纹理：64×64、7 级，第 i 级全填 i；每轮 64 个线程、每线程 4 个双字 */
#define D12P_SM66_LOD_W 64u
#define D12P_SM66_LOD_MIPS 7u
#define D12P_SM66_LOD_ROUNDS 6u
#define D12P_SM66_LOD_OUT (D12P_SM66_LOD_ROUNDS * D12P_SM6_THREADS * 4u)
/* MipLODBias = 1 的三轮里计入期望的偏置（D3D 规范未写明两个查询是否含偏置，按运行时含偏置的行为取值，见 d12p_sm66_calc_lod） */
#define D12P_SM66_LOD_QUERY_BIAS 1.0f
#define D12P_SM66_LOD_SAMPLE_BIAS 1.0f

/* 设备回答的能力。查询失败的项按 0 计，hr 留着写进明细行与原因。 */
typedef struct D12P_SM6_CAPS {
   HRESULT sm_hr;    /* D3D12_FEATURE_SHADER_MODEL 最后一次调用的返回值 */
   unsigned sm;      /* 设备回答的最高一档（D3D_SHADER_MODEL 取值）；查询失败为 0 */
   HRESULT opt0_hr;  /* D3D12_FEATURE_D3D12_OPTIONS */
   unsigned binding_tier; /* ResourceBindingTier；绑定层级 3 的三项按它决定是否运行 */
   HRESULT opt1_hr;  /* D3D12_FEATURE_D3D12_OPTIONS1 */
   unsigned wave_ops;
   unsigned lanes_min; /* WaveLaneCountMin，波相关两项的期望按它算 */
   unsigned lanes_max;
   HRESULT opt4_hr; /* D3D12_FEATURE_D3D12_OPTIONS4 */
   unsigned native16;
   HRESULT opt9_hr; /* D3D12_FEATURE_D3D12_OPTIONS9 */
   unsigned int64_typed;
   unsigned int64_groupshared;
   unsigned int64_shader; /* Int64ShaderOps；sm67_raw_gather64 按它决定是否运行 */
   HRESULT opt14_hr; /* D3D12_FEATURE_D3D12_OPTIONS14 */
   unsigned adv_tex;  /* AdvancedTextureOpsSupported */
   unsigned writeable_msaa;
   HRESULT opt21_hr; /* D3D12_FEATURE_D3D12_OPTIONS21 */
   unsigned cmp_grad_bias; /* SampleCmpGradientAndBiasSupported */
   HRESULT opt3_hr; /* D3D12_FEATURE_D3D12_OPTIONS3 */
   unsigned bary;   /* BarycentricsSupported；三个重心坐标图形项按它决定是否运行 */
   unsigned ext_cmd_info;  /* ExtendedCommandInfoSupported */
} D12P_SM6_CAPS;

/* 波宽。比对函数只有一个下标参数，这两项的期望要用波宽，因此放在这里，由派发之前填。 */
static unsigned d12p_sm6_lanes;

static void
d12p_sm6_caps(ID3D12Device *dev, D12P_SM6_CAPS *c)
{
   D3D12_FEATURE_DATA_D3D12_OPTIONS opt0;
   D3D12_FEATURE_DATA_D3D12_OPTIONS1 opt1;
   D3D12_FEATURE_DATA_D3D12_OPTIONS4 opt4;
   D3D12_FEATURE_DATA_D3D12_OPTIONS9 opt9;
   D3D12_FEATURE_DATA_D3D12_OPTIONS14 opt14;
   D3D12_FEATURE_DATA_D3D12_OPTIONS21 opt21;
   D3D12_FEATURE_DATA_D3D12_OPTIONS3 opt3;

   memset(c, 0, sizeof(*c));
   c->sm_hr = E_FAIL;
   /* 输入是运行时认识的最高一档：不认识时回 E_INVALIDARG，往下试一档 */
   for (unsigned level = (unsigned)D3D_HIGHEST_SHADER_MODEL; level >= (unsigned)D3D_SHADER_MODEL_6_0; level--) {
      D3D12_FEATURE_DATA_SHADER_MODEL sm;

      memset(&sm, 0, sizeof(sm));
      sm.HighestShaderModel = (D3D_SHADER_MODEL)level;
      c->sm_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_SHADER_MODEL, &sm, (UINT)sizeof(sm));
      if (SUCCEEDED(c->sm_hr)) {
         c->sm = (unsigned)sm.HighestShaderModel;
         break;
      }
   }
   memset(&opt0, 0, sizeof(opt0));
   c->opt0_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS, &opt0, (UINT)sizeof(opt0));
   if (SUCCEEDED(c->opt0_hr))
      c->binding_tier = (unsigned)opt0.ResourceBindingTier;
   memset(&opt1, 0, sizeof(opt1));
   c->opt1_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS1, &opt1, (UINT)sizeof(opt1));   if (SUCCEEDED(c->opt1_hr)) {
      c->wave_ops = opt1.WaveOps ? 1u : 0u;
      c->lanes_min = opt1.WaveLaneCountMin;
      c->lanes_max = opt1.WaveLaneCountMax;
      c->int64_shader = opt1.Int64ShaderOps ? 1u : 0u;
   }
   memset(&opt4, 0, sizeof(opt4));
   c->opt4_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS4, &opt4, (UINT)sizeof(opt4));
   if (SUCCEEDED(c->opt4_hr))
      c->native16 = opt4.Native16BitShaderOpsSupported ? 1u : 0u;
   memset(&opt9, 0, sizeof(opt9));
   c->opt9_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS9, &opt9, (UINT)sizeof(opt9));
   if (SUCCEEDED(c->opt9_hr)) {
      c->int64_typed = opt9.AtomicInt64OnTypedResourceSupported ? 1u : 0u;
      c->int64_groupshared = opt9.AtomicInt64OnGroupSharedSupported ? 1u : 0u;
   }
   memset(&opt14, 0, sizeof(opt14));
   c->opt14_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS14, &opt14, (UINT)sizeof(opt14));
   if (SUCCEEDED(c->opt14_hr)) {
      c->adv_tex = opt14.AdvancedTextureOpsSupported ? 1u : 0u;
      c->writeable_msaa = opt14.WriteableMSAATexturesSupported ? 1u : 0u;
   }
   memset(&opt21, 0, sizeof(opt21));
   c->opt21_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS21, &opt21, (UINT)sizeof(opt21));
   if (SUCCEEDED(c->opt21_hr)) {
      c->cmp_grad_bias = opt21.SampleCmpGradientAndBiasSupported ? 1u : 0u;
      c->ext_cmd_info = opt21.ExtendedCommandInfoSupported ? 1u : 0u;
   }
   memset(&opt3, 0, sizeof(opt3));
   c->opt3_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS3, &opt3, (UINT)sizeof(opt3));
   if (SUCCEEDED(c->opt3_hr))
      c->bary = opt3.BarycentricsSupported ? 1u : 0u;
}

/* D3D_SHADER_MODEL 的取值写成 6_5 这样的文本 */
static const char *
d12p_sm6_name(unsigned sm, char *buf, size_t sz)
{
   snprintf(buf, sz, "%u_%x", sm >> 4, sm & 0xfu);
   return buf;
}

static const struct d12p_pso_dxil *
d12p_sm6_find(const char *name)
{
   for (unsigned i = 0; i < d12p_sm6_dxil_count; i++)
      if (strcmp(d12p_sm6_dxil_table[i].name, name) == 0)
         return &d12p_sm6_dxil_table[i];
   return NULL;
}

/* 正整数 value 的 FP16 位模式。值取 1～127，都在这条路径能精确表示的范围内：
 * 指数是 floor(log2 value)，尾数是 value 去掉最高位。 */
static UINT32
d12p_sm6_half_bits(unsigned value)
{
   unsigned e = 0;

   while (value >= (2u << e))
      e++;
   return ((e + 15u) << 10) | ((value - (1u << e)) << (10u - e));
}

/*
 * sm6_wave_match：值为线程下标的最低位，掩码是同一波内值相同的线程的波内下标。
 * 每线程四个双字，第 i 个双字是波内下标 32i～32i+31 的位。波宽以上的位为 0。
 */
static UINT32
d12p_sm6_want_wave_match(UINT64 i)
{
   const unsigned lanes = d12p_sm6_lanes;
   const unsigned thread = (unsigned)(i / 4u);
   const unsigned word = (unsigned)(i % 4u);
   unsigned mask = 0;

   if (lanes == 0u || lanes > 128u)
      return 0;
   const unsigned lane = thread % lanes;
   for (unsigned k = 0; k < lanes; k++)
      if ((k & 1u) == (lane & 1u) && k / 32u == word)
         mask |= 1u << (k % 32u);
   return mask;
}

/*
 * sm6_wave_multiprefix：值为线程下标，掩码取同最低位的一组；前缀和只累加同组中波内下标
 * 比自己小的线程，不含自己。线程下标在整个工作组里连续，波内下标 k 的值是
 * 波序号×波宽 + k。
 */
static UINT32
d12p_sm6_want_wave_multiprefix(UINT64 i)
{
   const unsigned lanes = d12p_sm6_lanes;
   unsigned sum = 0;

   if (lanes == 0u || lanes > 128u || i >= D12P_SM6_THREADS)
      return 0;
   const unsigned wave = (unsigned)(i / lanes);
   const unsigned lane = (unsigned)(i % lanes);
   for (unsigned k = 0; k < lane; k++)
      if ((k & 1u) == (lane & 1u))
         sum += wave * lanes + k;
   return sum;
}

/* sm6_fp16：低 16 位是整数 2×下标+1（工作组里不超过 127），高 16 位是 1.0+2^-12 在 FP16
 * 里舍入的结果，即 1.0。 */
static UINT32
d12p_sm6_want_fp16(UINT64 i)
{
   if (i >= D12P_SM6_THREADS)
      return 0;
   return d12p_sm6_half_bits((unsigned)(2u * i + 1u)) | 0x3c000000u;
}

/*
 * sm6_dot4add：第一项的四个字节都是线程下标 + 1，第二项的四个字节是 2、3、4、5，
 * 累加值是 3×下标。四个乘积之和加上累加值，按无符号 32 位回绕。
 */
static UINT32
d12p_sm6_want_dot4add(UINT64 i)
{
   const UINT32 a = (UINT32)(i + 1u) * 0x01010101u;
   const UINT32 b = 0x05040302u;
   UINT32 acc = (UINT32)(i * 3u);

   for (unsigned k = 0; k < 4u; k++)
      acc += ((a >> (8u * k)) & 0xffu) * ((b >> (8u * k)) & 0xffu);
   return acc;
}

/*
 * sm6_int64_atomic：缓冲派发前清零。双字 0 起的 64 位值加 1 共 D12P_SM6_THREADS 次，
 * 双字 2 起的 64 位值加各线程的 下标+1，双字 4 起的 64 位值由 0 号线程比较交换成
 * 着色器里写的那一个常量。
 */
static UINT32
d12p_sm6_want_int64_atomic(UINT64 i)
{
   const UINT64 sum = (UINT64)D12P_SM6_THREADS * ((UINT64)D12P_SM6_THREADS + 1u) / 2u;

   switch (i) {
   case 0u:
      return D12P_SM6_THREADS;
   case 1u:
      return 0u;
   case 2u:
      return (UINT32)sum;
   case 3u:
      return (UINT32)(sum >> 32);
   case 4u:
      return 0x55667788u;
   case 5u:
      return 0x11223344u;
   default:
      return 0u;
   }
}

/*
 * sm6_denorm 的两份着色器：字 0～3 是探针写进去的输入（FP32 最小的反规格化数与 1.0、
 * FP16 最小的反规格化数与 1.0），字 4 是字 0 乘字 1 的位模式，字 5 是字 2 乘字 3 的
 * FP16 位模式。FP32 一项按 -denorm 的选择不同：冲零得 0，保留得原值。FP16 一份两种
 * 都是 0x0001：D3D12 要求 FP16 保留反规格化。
 */
static UINT32
d12p_sm6_want_denorm(UINT64 i, int ftz)
{
   switch (i) {
   case 0u:
      return 0x00000001u;
   case 1u:
      return 0x3f800000u;
   case 2u:
      return 0x00000001u;
   case 3u:
      return 0x00003c00u;
   case 4u:
      return ftz ? 0x00000000u : 0x00000001u;
   case 5u:
      return 0x00000001u;
   default:
      return 0u;
   }
}

static UINT32
d12p_sm6_want_denorm_ftz(UINT64 i)
{
   return d12p_sm6_want_denorm(i, 1);
}

static UINT32
d12p_sm6_want_denorm_preserve(UINT64 i)
{
   return d12p_sm6_want_denorm(i, 0);
}

/* sm6_wavesize16：[WaveSize(16)] 下波宽须是 16，波内下标是线程下标模 16 */
static UINT32
d12p_sm6_want_wavesize16(UINT64 i)
{
   if (i >= D12P_SM6_THREADS)
      return 0;
   return (16u << 16) | ((UINT32)i % 16u);
}

/* 单精度浮点数与它的位模式互转：导数与 LOD 两项的期望用浮点算，回读的是位模式 */
static float
d12p_sm6_f32(UINT32 bits)
{
   union {
      UINT32 u;
      float f;
   } v;

   v.u = bits;
   return v.f;
}

static UINT32
d12p_sm6_f32_bits(float f)
{
   union {
      UINT32 u;
      float f;
   } v;

   v.f = f;
   return v.u;
}

/* 两个位模式按浮点数值比：导数里的 0 与 -0 在数值上相同，实现取哪个符号都可以 */
static int
d12p_sm6_feq(UINT32 a, UINT32 b)
{
   return d12p_sm6_f32(a) == d12p_sm6_f32(b);
}

/* 一维四元组里 f(通道) = 通道平方，与 hlsl\sm66_deriv_1d.hlsl 同一算式 */
static float
d12p_sm6_deriv_1d_f(unsigned lane)
{
   return (float)(lane * lane);
}

/* 一维四元组的细导数：分量 0 取同一行里相邻两通道的差，分量 1 取同一列里相邻两通道的差 */
static float
d12p_sm6_deriv_1d_fine(unsigned lane, unsigned comp)
{
   const unsigned q = lane & ~3u;
   const unsigned k = lane & 3u;

   if (comp == 0u)
      return d12p_sm6_deriv_1d_f(q + 2u * (k >> 1) + 1u) - d12p_sm6_deriv_1d_f(q + 2u * (k >> 1));
   return d12p_sm6_deriv_1d_f(q + 2u + (k & 1u)) - d12p_sm6_deriv_1d_f(q + (k & 1u));
}

/*
 * sm66_deriv_1d 的核对：细导数逐通道比；粗导数要求本四元组四个通道相等，且等于本四元组
 * 某一行的细 x 或某一列的细 y。打印两列之和与粗导数取自哪一行（列）的四元组数，
 * 开发板据此核对实现取的值。
 */
static int
d12p_sm6_check_deriv_1d(unsigned idx, const char *test, const UINT32 *words, UINT64 n, char *why, size_t whysz)
{
   double sums[4] = { 0.0, 0.0, 0.0, 0.0 };
   unsigned cx_row[2] = { 0u, 0u };
   unsigned cy_col[2] = { 0u, 0u };
   char detail[192] = "";
   int ok = 1;

   if (n < (UINT64)D12P_SM6_THREADS * 4u) {
      snprintf(why, whysz, "field=dwords got=%llu want=%llu", (unsigned long long)n,
               (unsigned long long)(UINT64)D12P_SM6_THREADS * 4u);
      return 0;
   }
   for (unsigned q = 0; q < D12P_SM6_THREADS; q += 4u) {
      const UINT32 cx = words[q * 4u + 2u];
      const UINT32 cy = words[q * 4u + 3u];
      int cx_match = 0, cy_match = 0;

      for (unsigned k = 0; k < 4u; k++) {
         const unsigned lane = q + k;
         const UINT32 fine_x = d12p_sm6_f32_bits(d12p_sm6_deriv_1d_fine(lane, 0u));
         const UINT32 fine_y = d12p_sm6_f32_bits(d12p_sm6_deriv_1d_fine(lane, 1u));
         const UINT32 got_x = words[lane * 4u + 0u];
         const UINT32 got_y = words[lane * 4u + 1u];

         for (unsigned c = 0; c < 4u; c++)
            sums[c] += (double)d12p_sm6_f32(words[lane * 4u + c]);
         if (!d12p_sm6_feq(got_x, fine_x) && ok) {
            ok = 0;
            snprintf(detail, sizeof(detail), "index=%u lane=%u field=ddx_fine got=%g want=%g", lane * 4u, lane,
                     (double)d12p_sm6_f32(got_x), (double)d12p_sm6_f32(fine_x));
         }
         if (!d12p_sm6_feq(got_y, fine_y) && ok) {
            ok = 0;
            snprintf(detail, sizeof(detail), "index=%u lane=%u field=ddy_fine got=%g want=%g", lane * 4u + 1u, lane,
                     (double)d12p_sm6_f32(got_y), (double)d12p_sm6_f32(fine_y));
         }
         if (!d12p_sm6_feq(words[lane * 4u + 2u], cx) && ok) {
            ok = 0;
            snprintf(detail, sizeof(detail), "index=%u lane=%u field=ddx_coarse got=%g quad=%g", lane * 4u + 2u,
                     lane, (double)d12p_sm6_f32(words[lane * 4u + 2u]), (double)d12p_sm6_f32(cx));
         }
         if (!d12p_sm6_feq(words[lane * 4u + 3u], cy) && ok) {
            ok = 0;
            snprintf(detail, sizeof(detail), "index=%u lane=%u field=ddy_coarse got=%g quad=%g", lane * 4u + 3u,
                     lane, (double)d12p_sm6_f32(words[lane * 4u + 3u]), (double)d12p_sm6_f32(cy));
         }
         if (d12p_sm6_feq(cx, words[q * 4u + 0u]) || d12p_sm6_feq(cx, words[(q + 2u) * 4u + 0u]))
            cx_match = 1;
         if (d12p_sm6_feq(cy, words[q * 4u + 1u]) || d12p_sm6_feq(cy, words[(q + 1u) * 4u + 1u]))
            cy_match = 1;
      }
      if (!cx_match && ok) {
         ok = 0;
         snprintf(detail, sizeof(detail), "index=%u field=ddx_coarse got=%g fine=%g|%g", q * 4u + 2u,
                  (double)d12p_sm6_f32(cx), (double)d12p_sm6_f32(words[q * 4u + 0u]),
                  (double)d12p_sm6_f32(words[(q + 2u) * 4u + 0u]));
      }
      if (!cy_match && ok) {
         ok = 0;
         snprintf(detail, sizeof(detail), "index=%u field=ddy_coarse got=%g fine=%g|%g", q * 4u + 3u,
                  (double)d12p_sm6_f32(cy), (double)d12p_sm6_f32(words[q * 4u + 1u]),
                  (double)d12p_sm6_f32(words[(q + 1u) * 4u + 1u]));
      }
      cx_row[d12p_sm6_feq(cx, words[q * 4u + 0u]) ? 0u : 1u]++;
      cy_col[d12p_sm6_feq(cy, words[q * 4u + 1u]) ? 0u : 1u]++;
   }

   printf("D12P-SM6 a%u test=%s lane0=%g,%g,%g,%g lane60=%g,%g,%g,%g sums=%g,%g,%g,%g "
          "coarse_x=row0:%u,row1:%u coarse_y=col0:%u,col1:%u\n",
          idx, test, (double)d12p_sm6_f32(words[0u]), (double)d12p_sm6_f32(words[1u]),
          (double)d12p_sm6_f32(words[2u]), (double)d12p_sm6_f32(words[3u]),
          (double)d12p_sm6_f32(words[60u * 4u]), (double)d12p_sm6_f32(words[60u * 4u + 1u]),
          (double)d12p_sm6_f32(words[60u * 4u + 2u]), (double)d12p_sm6_f32(words[60u * 4u + 3u]), sums[0], sums[1],
          sums[2], sums[3], cx_row[0], cx_row[1], cy_col[0], cy_col[1]);
   if (!ok)
      snprintf(why, whysz, "%s", detail);
   return ok;
}

/* 二维四元组里 f(x,y) = x*y + x*x，与 hlsl\sm66_deriv_2d.hlsl 同一算式 */
static float
d12p_sm6_deriv_2d_f(unsigned x, unsigned y)
{
   return (float)(x * y + x * x);
}

/* 二维四元组的细导数：分量 0 取同一行相邻两列的差，分量 1 取同一列相邻两行的差 */
static float
d12p_sm6_deriv_2d_fine(unsigned x, unsigned y, unsigned comp)
{
   const unsigned x0 = x & ~1u;
   const unsigned y0 = y & ~1u;

   if (comp == 0u)
      return d12p_sm6_deriv_2d_f(x0 + 1u, y) - d12p_sm6_deriv_2d_f(x0, y);
   return d12p_sm6_deriv_2d_f(x, y0 + 1u) - d12p_sm6_deriv_2d_f(x, y0);
}

/* sm66_deriv_2d 的一个 (x,y) 在线程下标与四元组里的位置 */
#define D12P_SM66_D2_LANE(x, y) (((y)*8u + (x)) * 4u)

/*
 * sm66_deriv_2d 的核对：规则与一维相同，四元组是 (2i,2j)、(2i+1,2j)、(2i,2j+1)、
 * (2i+1,2j+1)。粗 x 取本四元组某一行的细 x，粗 y 取某一列的细 y。
 */
static int
d12p_sm6_check_deriv_2d(unsigned idx, const char *test, const UINT32 *words, UINT64 n, char *why, size_t whysz)
{
   double sums[4] = { 0.0, 0.0, 0.0, 0.0 };
   unsigned cx_row[2] = { 0u, 0u };
   unsigned cy_col[2] = { 0u, 0u };
   char detail[192] = "";
   int ok = 1;

   if (n < (UINT64)D12P_SM6_THREADS * 4u) {
      snprintf(why, whysz, "field=dwords got=%llu want=%llu", (unsigned long long)n,
               (unsigned long long)(UINT64)D12P_SM6_THREADS * 4u);
      return 0;
   }
   for (unsigned y0 = 0; y0 < 8u; y0 += 2u) {
      for (unsigned x0 = 0; x0 < 8u; x0 += 2u) {
         const unsigned lanes[4] = { D12P_SM66_D2_LANE(x0, y0), D12P_SM66_D2_LANE(x0 + 1u, y0),
                                     D12P_SM66_D2_LANE(x0, y0 + 1u), D12P_SM66_D2_LANE(x0 + 1u, y0 + 1u) };
         const UINT32 cx = words[lanes[0] + 2u];
         const UINT32 cy = words[lanes[0] + 3u];
         int cx_match = 0, cy_match = 0;

         for (unsigned k = 0; k < 4u; k++) {
            const unsigned x = x0 + (k & 1u);
            const unsigned y = y0 + (k >> 1);
            const UINT32 fine_x = d12p_sm6_f32_bits(d12p_sm6_deriv_2d_fine(x, y, 0u));
            const UINT32 fine_y = d12p_sm6_f32_bits(d12p_sm6_deriv_2d_fine(x, y, 1u));
            const UINT32 got_x = words[lanes[k] + 0u];
            const UINT32 got_y = words[lanes[k] + 1u];
            char field[32];

            for (unsigned c = 0; c < 4u; c++)
               sums[c] += (double)d12p_sm6_f32(words[lanes[k] + c]);
            if (!d12p_sm6_feq(got_x, fine_x) && ok) {
               ok = 0;
               snprintf(field, sizeof(field), "ddx_fine(%u,%u)", x, y);
               snprintf(detail, sizeof(detail), "index=%u field=%s got=%g want=%g", lanes[k], field,
                        (double)d12p_sm6_f32(got_x), (double)d12p_sm6_f32(fine_x));
            }
            if (!d12p_sm6_feq(got_y, fine_y) && ok) {
               ok = 0;
               snprintf(field, sizeof(field), "ddy_fine(%u,%u)", x, y);
               snprintf(detail, sizeof(detail), "index=%u field=%s got=%g want=%g", lanes[k] + 1u, field,
                        (double)d12p_sm6_f32(got_y), (double)d12p_sm6_f32(fine_y));
            }
            if (!d12p_sm6_feq(words[lanes[k] + 2u], cx) && ok) {
               ok = 0;
               snprintf(detail, sizeof(detail), "index=%u field=ddx_coarse(%u,%u) got=%g quad=%g", lanes[k] + 2u, x, y,
                        (double)d12p_sm6_f32(words[lanes[k] + 2u]), (double)d12p_sm6_f32(cx));
            }
            if (!d12p_sm6_feq(words[lanes[k] + 3u], cy) && ok) {
               ok = 0;
               snprintf(detail, sizeof(detail), "index=%u field=ddy_coarse(%u,%u) got=%g quad=%g", lanes[k] + 3u, x, y,
                        (double)d12p_sm6_f32(words[lanes[k] + 3u]), (double)d12p_sm6_f32(cy));
            }
         }
         if (d12p_sm6_feq(cx, words[lanes[0] + 0u]) || d12p_sm6_feq(cx, words[lanes[2] + 0u]))
            cx_match = 1;
         if (d12p_sm6_feq(cy, words[lanes[0] + 1u]) || d12p_sm6_feq(cy, words[lanes[1] + 1u]))
            cy_match = 1;
         if (!cx_match && ok) {
            ok = 0;
            snprintf(detail, sizeof(detail), "index=%u field=ddx_coarse got=%g fine=%g|%g", lanes[0] + 2u,
                     (double)d12p_sm6_f32(cx), (double)d12p_sm6_f32(words[lanes[0] + 0u]),
                     (double)d12p_sm6_f32(words[lanes[2] + 0u]));
         }
         if (!cy_match && ok) {
            ok = 0;
            snprintf(detail, sizeof(detail), "index=%u field=ddy_coarse got=%g fine=%g|%g", lanes[0] + 3u,
                     (double)d12p_sm6_f32(cy), (double)d12p_sm6_f32(words[lanes[0] + 1u]),
                     (double)d12p_sm6_f32(words[lanes[1] + 1u]));
         }
         cx_row[d12p_sm6_feq(cx, words[lanes[0] + 0u]) ? 0u : 1u]++;
         cy_col[d12p_sm6_feq(cy, words[lanes[0] + 1u]) ? 0u : 1u]++;
      }
   }

   printf("D12P-SM6 a%u test=%s (0,0)=%g,%g,%g,%g (1,1)=%g,%g,%g,%g (2,1)=%g,%g,%g,%g "
          "(3,3)=%g,%g,%g,%g (7,7)=%g,%g,%g,%g sums=%g,%g,%g,%g coarse_x=y0:%u,y1:%u coarse_y=x0:%u,x1:%u\n",
          idx, test, (double)d12p_sm6_f32(words[D12P_SM66_D2_LANE(0u, 0u) + 0u]),
          (double)d12p_sm6_f32(words[D12P_SM66_D2_LANE(0u, 0u) + 1u]),
          (double)d12p_sm6_f32(words[D12P_SM66_D2_LANE(0u, 0u) + 2u]),
          (double)d12p_sm6_f32(words[D12P_SM66_D2_LANE(0u, 0u) + 3u]),
          (double)d12p_sm6_f32(words[D12P_SM66_D2_LANE(1u, 1u) + 0u]),
          (double)d12p_sm6_f32(words[D12P_SM66_D2_LANE(1u, 1u) + 1u]),
          (double)d12p_sm6_f32(words[D12P_SM66_D2_LANE(1u, 1u) + 2u]),
          (double)d12p_sm6_f32(words[D12P_SM66_D2_LANE(1u, 1u) + 3u]),
          (double)d12p_sm6_f32(words[D12P_SM66_D2_LANE(2u, 1u) + 0u]),
          (double)d12p_sm6_f32(words[D12P_SM66_D2_LANE(2u, 1u) + 1u]),
          (double)d12p_sm6_f32(words[D12P_SM66_D2_LANE(2u, 1u) + 2u]),
          (double)d12p_sm6_f32(words[D12P_SM66_D2_LANE(2u, 1u) + 3u]),
          (double)d12p_sm6_f32(words[D12P_SM66_D2_LANE(3u, 3u) + 0u]),
          (double)d12p_sm6_f32(words[D12P_SM66_D2_LANE(3u, 3u) + 1u]),
          (double)d12p_sm6_f32(words[D12P_SM66_D2_LANE(3u, 3u) + 2u]),
          (double)d12p_sm6_f32(words[D12P_SM66_D2_LANE(3u, 3u) + 3u]),
          (double)d12p_sm6_f32(words[D12P_SM66_D2_LANE(7u, 7u) + 0u]),
          (double)d12p_sm6_f32(words[D12P_SM66_D2_LANE(7u, 7u) + 1u]),
          (double)d12p_sm6_f32(words[D12P_SM66_D2_LANE(7u, 7u) + 2u]),
          (double)d12p_sm6_f32(words[D12P_SM66_D2_LANE(7u, 7u) + 3u]), sums[0], sums[1], sums[2], sums[3],
          cx_row[0], cx_row[1], cy_col[0], cy_col[1]);
   if (!ok)
      snprintf(why, whysz, "%s", detail);
   return ok;
}

/* 一个 32 位打包值：四个值各取低 8 位，第 i 个值占第 i 个字节 */
static UINT32
d12p_sm6_pack_bits(const int v[4])
{
   UINT32 r = 0;

   for (unsigned i = 0; i < 4u; i++)
      r |= ((UINT32)v[i] & 0xffu) << (8u * i);
   return r;
}

/* 一个 32 位打包值：四个值先钳制到 [lo, hi]，再各取低 8 位 */
static UINT32
d12p_sm6_pack_clamp(const int v[4], int lo, int hi)
{
   UINT32 r = 0;

   for (unsigned i = 0; i < 4u; i++) {
      const int c = v[i] < lo ? lo : (v[i] > hi ? hi : v[i]);

      r |= ((UINT32)c & 0xffu) << (8u * i);
   }
   return r;
}

/*
 * sm66_pack：输入与 hlsl\sm66_pack.hlsl 相同，期望按同一字节次序算出。十二个双字依次是
 * 四个打包值、unpack_u8u32 的四个分量与 unpack_s8s32 的四个分量（符号扩展后按无符号存）。
 */
static UINT32
d12p_sm6_want_pack(UINT64 i)
{
   static const int a[4] = { 0x112, 0x34, 0x56, 0x178 };
   static const int b[4] = { -1, 2, -128, 127 };
   static const int c[4] = { -200, -1, 100, 300 };
   const UINT32 clamped = d12p_sm6_pack_clamp(c, -128, 127);

   switch (i) {
   case 0u:
      return d12p_sm6_pack_bits(a);
   case 1u:
      return d12p_sm6_pack_bits(b);
   case 2u:
      return d12p_sm6_pack_clamp(c, 0, 255);
   case 3u:
      return clamped;
   default:
      break;
   }
   if (i < 8u)
      return (clamped >> (8u * (unsigned)(i - 4u))) & 0xffu;
   if (i < 12u) {
      int v = (int)((clamped >> (8u * (unsigned)(i - 8u))) & 0xffu);

      if (v >= 128)
         v -= 256;
      return (UINT32)v;
   }
   return 0u;
}

/* sm66_helper_cs：计算着色器里每个线程都不是辅助线程，64 个双字都是 0 */
static UINT32
d12p_sm6_want_helper_cs(UINT64 i)
{
   (void)i;
   return 0u;
}

/*
 * sm66_int64_heap：64 个线程各对偏移 0 加 2^32 + 线程下标，再对偏移 8 取线程下标左移
 * 40 位后的最大值。偏移 0 是两个双字，偏移 8 也是两个双字。
 */
static UINT32
d12p_sm6_want_int64_heap(UINT64 i)
{
   UINT64 add = 0ull;
   UINT64 mx = 0ull;

   for (unsigned k = 0; k < D12P_SM6_THREADS; k++) {
      add += (1ull << 32) + (UINT64)k;
      if (((UINT64)k << 40) > mx)
         mx = (UINT64)k << 40;
   }
   switch (i) {
   case 0u:
      return (UINT32)add;
   case 1u:
      return (UINT32)(add >> 32);
   case 2u:
      return (UINT32)mx;
   case 3u:
      return (UINT32)(mx >> 32);
   default:
      return 0u;
   }
}

/* 一项的 SKIP 行：最高着色器模型低于该项的档位 */
static void
d12p_sm6_skip(const char *test, unsigned need, unsigned have)
{
   char need_txt[16], have_txt[16];

   printf("TEST %-12s SKIP reason=shader_model need=%s have=%s\n", test, d12p_sm6_name(need, need_txt, sizeof(need_txt)),
          d12p_sm6_name(have, have_txt, sizeof(have_txt)));
}

/*
 * 一项的一轮：建输出缓冲（原始 UAV）、描述符堆与计算管线状态，派发一组，把写成的内容拷进
 * 回读缓冲，与 want 算出的期望逐项比对。seed 非空时先把它写进输出缓冲，派发之前转成
 * UNORDERED_ACCESS，使着色器读到的是运行时的值而不是编译期常量。
 * check 非空时不逐个双字比 want，改由它看整个回读缓冲（四元组的导数要跨通道看），
 * 它返回 0 时把第一处不符写进 why。
 * 返回 1 = 全部相符；0 = 失败，why 写第一处不符的下标、实测值与期望值，或失败的那一步与 hr。
 * 各项都在自己的设备上建拆对象，返回前全部释放。
 */
static int
d12p_sm6_dispatch(unsigned idx, ID3D12Device *dev, const char *test, const char *shader,
                  const UINT32 *seed, unsigned seed_dwords, UINT64 bytes, UINT32 (*want)(UINT64),
                  int (*check)(unsigned idx, const char *test, const UINT32 *words, UINT64 n, char *why,
                               size_t whysz),
                  char *why, size_t whysz)
{
   static const struct d12p_pso_span span_uav[] = {
      { D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1u, 0u, 0u },
   };
   const struct d12p_pso_dxil *sh = d12p_sm6_find(shader);
   D12P_COMPUTE_PASS pass;
   ID3D12DescriptorHeap *heap = NULL;
   ID3D12Resource *out = NULL;
   ID3D12Resource *up = NULL;
   ID3D12Resource *rb = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   D3D12_DESCRIPTOR_RANGE1 ranges[1];
   D3D12_ROOT_PARAMETER1 params[1];
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   D12P_CMD_RUN exec;
   SIZE_T cpu = 0;
   UINT64 heap_gpu = 0;
   UINT increment = 0;
   UINT64 out_bytes = bytes;
   UINT64 first = 0;
   UINT64 diff = 0;
   UINT32 got = 0;
   UINT32 expect = 0;
   HRESULT pass_hr;
   HRESULT res_hr = E_FAIL;
   HRESULT map_hr = S_OK; /* 没有预填时不映射，留在 S_OK */
   HRESULT heap_hr = E_FAIL;
   HRESULT open_hr = E_FAIL;
   HRESULT close_hr = E_FAIL;
   HRESULT read_hr = E_FAIL;
   const char *stage = "container";
   UINT32 got_words[8];
   UINT32 want_words[8];
   unsigned nwords = 0;
   char whybuf[192];
   int ok = 1;

   if ((UINT64)seed_dwords * 4u > out_bytes)
      out_bytes = (UINT64)seed_dwords * 4u;

   pass_hr = d12p_compute_pass_create(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE, &pass);
   if (SUCCEEDED(pass_hr)) {
      res_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, out_bytes, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                                  &out);
      if (SUCCEEDED(res_hr) && seed_dwords != 0u)
         res_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, (UINT64)seed_dwords * 4u, D3D12_RESOURCE_FLAG_NONE,
                                     &up);
      if (SUCCEEDED(res_hr))
         res_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, bytes, D3D12_RESOURCE_FLAG_NONE, &rb);
   }
   if (SUCCEEDED(res_hr) && up != NULL) {
      D3D12_RANGE none = { 0, 0 }; /* 只写：CPU 不会读回 */
      void *p = NULL;

      map_hr = up->lpVtbl->Map(up, 0, &none, &p);
      if (SUCCEEDED(map_hr) && p != NULL) {
         memcpy(p, seed, (size_t)seed_dwords * 4u);
         up->lpVtbl->Unmap(up, 0, NULL);
      } else {
         map_hr = FAILED(map_hr) ? map_hr : E_FAIL;
      }
   }
   if (SUCCEEDED(res_hr) && (up == NULL || SUCCEEDED(map_hr))) {
      heap_hr = d12p_bind_create(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1u,
                                 D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, &heap);
      if (SUCCEEDED(heap_hr) && heap != NULL) {
         d12p_bind_starts(heap, &cpu, &heap_gpu);
         increment = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
         if (increment == 0)
            heap_hr = E_FAIL;
      }
   }
   printf("D12P-SM6 a%u test=%s shader=%s stage=setup pass_hr=0x%08lx buf_hr=0x%08lx map_hr=0x%08lx "
          "heap_hr=0x%08lx increment=%u bytes=%llu\n",
          idx, test, shader, (unsigned long)pass_hr, (unsigned long)res_hr, (unsigned long)map_hr,
          (unsigned long)heap_hr, (unsigned)increment, (unsigned long long)out_bytes);
   if (FAILED(pass_hr)) {
      ok = 0;
      snprintf(whybuf, sizeof(whybuf), "stage=pass_hr=0x%08lx", (unsigned long)pass_hr);
   } else if (FAILED(res_hr)) {
      ok = 0;
      snprintf(whybuf, sizeof(whybuf), "stage=buffers hr=0x%08lx", (unsigned long)res_hr);
   } else if (FAILED(map_hr) && up != NULL) {
      ok = 0;
      snprintf(whybuf, sizeof(whybuf), "stage=map_prefill hr=0x%08lx", (unsigned long)map_hr);
   } else if (FAILED(heap_hr) || heap == NULL) {
      ok = 0;
      snprintf(whybuf, sizeof(whybuf), "stage=heap hr=0x%08lx increment=%u", (unsigned long)heap_hr, (unsigned)increment);
   }

   /* 视图：输出缓冲的第 0 个双字起，个数按双字算 */
   if (ok) {
      d12p_compute_uav(dev, out, NULL, DXGI_FORMAT_R32_TYPELESS, 0u, (unsigned)(out_bytes / 4u), 0u, 0u,
                       d12p_bind_slot(cpu, 0u, increment));
      const HRESULT removed = dev->lpVtbl->GetDeviceRemovedReason(dev);

      printf("D12P-SM6 a%u test=%s shader=%s stage=view removed=0x%08lx\n", idx, test, shader, (unsigned long)removed);
      if (removed != S_OK) {
         /* 建视图没有返回值：建完之后设备被移除就是视图被拒 */
         ok = 0;
         snprintf(whybuf, sizeof(whybuf), "stage=view removed=0x%08lx", (unsigned long)removed);
      }
   }

   if (ok) {
      if (!d12p_pso_container_ok(sh)) {
         stage = "container";
         open_hr = E_FAIL;
      } else {
         d12p_pso_fill_tables(ranges, params, 1u, span_uav, &ver);
         stage = "serialize";
         open_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
         if (SUCCEEDED(open_hr) && rs != NULL) {
            stage = "pso";
            open_hr = d12p_pso_open_cs(dev, rs, sh, &pso);
         }
      }
      if (SUCCEEDED(open_hr) && (rs == NULL || pso == NULL))
         open_hr = E_FAIL;
      printf("D12P-SM6 a%u test=%s shader=%s stage=%s hr=0x%08lx\n", idx, test, shader, stage,
             (unsigned long)open_hr);
      if (FAILED(open_hr)) {
         ok = 0;
         snprintf(whybuf, sizeof(whybuf), "shader=%s stage=%s hr=0x%08lx", shader, stage, (unsigned long)open_hr);
      }
   }

   if (ok) {
      ID3D12GraphicsCommandList *cl = pass.list;

      if (up != NULL) {
         cl->lpVtbl->CopyBufferRegion(cl, out, 0, up, 0, (UINT64)seed_dwords * 4u);
         d12p_compute_transition(cl, out, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
      } else {
         d12p_compute_transition(cl, out, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
      }
      cl->lpVtbl->SetDescriptorHeaps(cl, 1, &heap);
      cl->lpVtbl->SetComputeRootSignature(cl, rs);
      cl->lpVtbl->SetPipelineState(cl, pso);
      cl->lpVtbl->SetComputeRootDescriptorTable(cl, 0, d12p_compute_gpu_slot(heap_gpu, 0u, increment));
      cl->lpVtbl->Dispatch(cl, 1u, 1u, 1u);
      d12p_compute_transition(cl, out, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
      cl->lpVtbl->CopyBufferRegion(cl, rb, 0, out, 0, bytes);
      close_hr = cl->lpVtbl->Close(cl);
      d12p_cmd_execute_wait(dev, pass.queue, cl, &exec);

      if (SUCCEEDED(close_hr) && exec.wait == WAIT_OBJECT_0) {
         D3D12_RANGE all;
         D3D12_RANGE none = { 0, 0 }; /* 只读：没有写回 */
         void *p = NULL;

         all.Begin = 0;
         all.End = (SIZE_T)bytes;
         read_hr = rb->lpVtbl->Map(rb, 0, &all, &p);
         if (SUCCEEDED(read_hr) && p != NULL) {
            const UINT32 *words = (const UINT32 *)p;
            const UINT64 n = bytes / 4u;

            nwords = n < 8u ? (unsigned)n : 8u;
            if (check != NULL) {
               if (!check(idx, test, words, n, whybuf, sizeof(whybuf)))
                  diff = 1u;
            } else {
               for (UINT64 i = 0; i < n; i++) {
                  if (i < (UINT64)nwords) {
                     got_words[i] = words[i];
                     want_words[i] = want(i);
                  }
                  if (words[i] != want(i)) {
                     if (diff == 0) {
                        first = i;
                        got = words[i];
                        expect = want(i);
                     }
                     diff++;
                  }
               }
               if (diff == 0) {
                  got = n > 0u ? words[0] : 0u;
                  expect = n > 0u ? want(0) : 0u;
               }
            }
            rb->lpVtbl->Unmap(rb, 0, &none);
         } else {
            read_hr = FAILED(read_hr) ? read_hr : E_FAIL;
         }
      }
      if (check != NULL)
         printf("D12P-SM6 a%u test=%s shader=%s dispatch=1,1,1 close_hr=0x%08lx fence_hr=0x%08lx wait=%lu "
                "read_hr=0x%08lx diff=%llu check=%s\n",
                idx, test, shader, (unsigned long)close_hr, (unsigned long)exec.fence_hr, (unsigned long)exec.wait,
                (unsigned long)read_hr, (unsigned long long)diff, diff == 0u ? "ok" : "fail");
      else
         printf("D12P-SM6 a%u test=%s shader=%s dispatch=1,1,1 close_hr=0x%08lx fence_hr=0x%08lx wait=%lu "
                "read_hr=0x%08lx diff=%llu first=%llu got=0x%08lx want=0x%08lx\n",
                idx, test, shader, (unsigned long)close_hr, (unsigned long)exec.fence_hr,
                (unsigned long)exec.wait, (unsigned long)read_hr, (unsigned long long)diff, (unsigned long long)first,
                (unsigned long)got, (unsigned long)expect);
      /* 不符时把回读的前几个双字与期望都写出来：板上与 WARP 上的判读都要用 */
      if (diff != 0 && check == NULL) {
         printf("D12P-SM6 a%u test=%s shader=%s readback=", idx, test, shader);
         for (unsigned i = 0; i < nwords; i++)
            printf("%s0x%08lx", i == 0u ? "" : ",", (unsigned long)got_words[i]);
         printf(" want=");
         for (unsigned i = 0; i < nwords; i++)
            printf("%s0x%08lx", i == 0u ? "" : ",", (unsigned long)want_words[i]);
         printf("\n");
      }
      if (FAILED(close_hr)) {
         ok = 0;
         snprintf(whybuf, sizeof(whybuf), "shader=%s stage=close hr=0x%08lx", shader, (unsigned long)close_hr);
      } else if (exec.wait != WAIT_OBJECT_0) {
         ok = 0;
         snprintf(whybuf, sizeof(whybuf), "shader=%s stage=wait wait=%lu fence_hr=0x%08lx signal_hr=0x%08lx", shader,
                  (unsigned long)exec.wait, (unsigned long)exec.fence_hr, (unsigned long)exec.signal_hr);
      } else if (FAILED(read_hr)) {
         ok = 0;
         snprintf(whybuf, sizeof(whybuf), "shader=%s read_hr=0x%08lx", shader, (unsigned long)read_hr);
      } else if (diff != 0 && check == NULL) {
         ok = 0;
         snprintf(whybuf, sizeof(whybuf), "shader=%s index=%llu got=0x%08lx want=0x%08lx read_hr=0x%08lx", shader,
                  (unsigned long long)first, (unsigned long)got, (unsigned long)expect, (unsigned long)read_hr);
      } else if (diff != 0) {
         /* 检查函数已把第一处不符写进 whybuf */
         ok = 0;
      }
   }

   if (!ok && why[0] == '\0')
      snprintf(why, whysz, "%s", whybuf);

   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   if (out != NULL)
      out->lpVtbl->Release(out);
   if (up != NULL)
      up->lpVtbl->Release(up);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   d12p_compute_pass_destroy(&pass);
   return ok;
}

/*
 * 一项的公共流程：查最高着色器模型，低于 need 时打 SKIP；否则派发一轮并打 TEST 行。
 * uses_lanes 非 0 的项要求 OPTIONS1 报出波宽，没有报时记失败（没有波宽算不出期望，
 * 不能当作通过）。
 *
 * need_lanes 非 0 的项要用着色器声明的波宽（[WaveSize(n)]），该波宽须落在设备报出的
 * [WaveLaneCountMin, WaveLaneCountMax] 区间内：D3D12 运行时按这个区间校验着色器声明的
 * 波宽，区间外的一律在 CreateComputePipelineState 上拒绝（HLSL_SM_6_6_WaveSize.md 的
 * Runtime Validation 与 Device Behavior 两条）。因此不在区间内时这一项打 SKIP：设备的
 * 波宽没有这么宽，不是驱动或本项的错，也不该记失败。判定放在档位之后：开发板停在 6.5
 * 时先命中 reason=shader_model，电脑上的 WARP 报 [4,4] 才命中 reason=wave_size。
 */
static void
d12p_sm6_item(unsigned idx, ID3D12Device *dev, const char *test, const char *shader, unsigned need, int uses_lanes,
              unsigned need_lanes, const UINT32 *seed, unsigned seed_dwords, UINT64 bytes,
              UINT32 (*want)(UINT64))
{
   D12P_SM6_CAPS caps;
   char why[192] = "";

   d12p_sm6_caps(dev, &caps);
   if (FAILED(caps.sm_hr)) {
      snprintf(why, sizeof(why), "stage=shader_model hr=0x%08lx", (unsigned long)caps.sm_hr);
      d12p_test(test, 0, why);
      return;
   }
   if (caps.sm < need) {
      d12p_sm6_skip(test, need, caps.sm);
      return;
   }
   if ((uses_lanes || need_lanes != 0u) && FAILED(caps.opt1_hr)) {
      snprintf(why, sizeof(why), "stage=options1 hr=0x%08lx", (unsigned long)caps.opt1_hr);
      d12p_test(test, 0, why);
      return;
   }
   if (uses_lanes && caps.lanes_min == 0u) {
      snprintf(why, sizeof(why), "stage=options1 hr=0x%08lx lanes=0", (unsigned long)caps.opt1_hr);
      d12p_test(test, 0, why);
      return;
   }
   /* 声明的波宽不在设备报出的区间内：建不出管线，打 SKIP 不判定 */
   if (need_lanes != 0u && (caps.lanes_min > need_lanes || caps.lanes_max < need_lanes)) {
      printf("TEST %-12s SKIP reason=wave_size need=%u lanes=%u..%u\n", test, need_lanes, caps.lanes_min,
             caps.lanes_max);
      return;
   }
   d12p_sm6_lanes = caps.lanes_min;
   d12p_test(test, d12p_sm6_dispatch(idx, dev, test, shader, seed, seed_dwords, bytes, want, NULL, why, sizeof(why)), why);
}

static void
d12p_sm6_wave_match(unsigned idx, ID3D12Device *dev)
{
   d12p_sm6_item(idx, dev, "sm6_wave_match", "sm6_wave_match", 0x65u, 1, 0u, NULL, 0u,
                 (UINT64)D12P_SM6_THREADS * 16u, d12p_sm6_want_wave_match);
}

static void
d12p_sm6_wave_multiprefix(unsigned idx, ID3D12Device *dev)
{
   d12p_sm6_item(idx, dev, "sm6_wave_multiprefix", "sm6_wave_multiprefix", 0x65u, 1, 0u, NULL, 0u,
                 (UINT64)D12P_SM6_THREADS * 4u, d12p_sm6_want_wave_multiprefix);
}

static void
d12p_sm6_fp16(unsigned idx, ID3D12Device *dev)
{
   d12p_sm6_item(idx, dev, "sm6_fp16", "sm6_fp16", 0x62u, 0, 0u, NULL, 0u,
                 (UINT64)D12P_SM6_THREADS * 4u, d12p_sm6_want_fp16);
}

/*
 * sm6_denorm：两份 cs_6_2 着色器（-denorm ftz 与 -denorm preserve）各派发一轮，输入都是
 * 探针写进同一个原始 UAV 的四个双字。两份都对才 PASS；失败时 TEST 行写明是哪一份、哪个
 * 字与取值，其余一份照跑，使两份的结果都出现在明细行里。
 */
static void
d12p_sm6_denorm(unsigned idx, ID3D12Device *dev)
{
   static const UINT32 seed[D12P_SM6_WORDS] = { 0x00000001u, 0x3f800000u, 0x00000001u, 0x00003c00u, 0u, 0u };
   D12P_SM6_CAPS caps;
   char why[192] = "";
   int ftz_ok = 0;
   int preserve_ok = 0;

   d12p_sm6_caps(dev, &caps);
   if (FAILED(caps.sm_hr)) {
      snprintf(why, sizeof(why), "stage=shader_model hr=0x%08lx", (unsigned long)caps.sm_hr);
      d12p_test("sm6_denorm", 0, why);
      return;
   }
   if (caps.sm < 0x62u) {
      d12p_sm6_skip("sm6_denorm", 0x62u, caps.sm);
      return;
   }
   ftz_ok = d12p_sm6_dispatch(idx, dev, "sm6_denorm", "sm6_denorm_ftz", seed, D12P_SM6_WORDS,
                              (UINT64)D12P_SM6_WORDS * 4u, d12p_sm6_want_denorm_ftz, NULL, why, sizeof(why));
   preserve_ok = d12p_sm6_dispatch(idx, dev, "sm6_denorm", "sm6_denorm_preserve", seed, D12P_SM6_WORDS,
                                   (UINT64)D12P_SM6_WORDS * 4u, d12p_sm6_want_denorm_preserve, NULL, why, sizeof(why));
   d12p_test("sm6_denorm", ftz_ok && preserve_ok, why);
}

static void
d12p_sm6_dot4add(unsigned idx, ID3D12Device *dev)
{
   d12p_sm6_item(idx, dev, "sm6_dot4add", "sm6_dot4add", 0x64u, 0, 0u, NULL, 0u,
                 (UINT64)D12P_SM6_THREADS * 4u, d12p_sm6_want_dot4add);
}

static void
d12p_sm6_int64_atomic(unsigned idx, ID3D12Device *dev)
{
   static const UINT32 zero[D12P_SM6_WORDS] = { 0u, 0u, 0u, 0u, 0u, 0u };

   d12p_sm6_item(idx, dev, "sm6_int64_atomic", "sm6_int64_atomic", 0x66u, 0, 0u, zero,
                 D12P_SM6_WORDS, (UINT64)D12P_SM6_WORDS * 4u, d12p_sm6_want_int64_atomic);
}

static void
d12p_sm6_wavesize16(unsigned idx, ID3D12Device *dev)
{
   d12p_sm6_item(idx, dev, "sm6_wavesize16", "sm6_wavesize16", 0x66u, 0, 16u, NULL, 0u,
                 (UINT64)D12P_SM6_THREADS * 4u, d12p_sm6_want_wavesize16);
}

/*
 * 求导两项的公共流程：查最高着色器模型，低于 6.6 时打 SKIP；否则派发一组（64 个线程、
 * 每线程 16 字节），回读后交给 check 按四元组的规则核对。两项的工作组形状不同（1D 是
 * 64×1×1，2D 是 8×8×1），但线程数与每个线程写的字节数相同。
 */
static void
d12p_sm66_deriv(unsigned idx, ID3D12Device *dev, const char *test, const char *shader,
                int (*check)(unsigned idx, const char *test, const UINT32 *words, UINT64 n, char *why,
                             size_t whysz))
{
   D12P_SM6_CAPS caps;
   char why[192] = "";

   d12p_sm6_caps(dev, &caps);
   if (FAILED(caps.sm_hr)) {
      snprintf(why, sizeof(why), "stage=shader_model hr=0x%08lx", (unsigned long)caps.sm_hr);
      d12p_test(test, 0, why);
      return;
   }
   if (caps.sm < 0x66u) {
      d12p_sm6_skip(test, 0x66u, caps.sm);
      return;
   }
   d12p_test(test,
             d12p_sm6_dispatch(idx, dev, test, shader, NULL, 0u, (UINT64)D12P_SM6_THREADS * 16u, NULL, check, why,
                               sizeof(why)),
             why);
}

static void
d12p_sm66_deriv_1d(unsigned idx, ID3D12Device *dev)
{
   d12p_sm66_deriv(idx, dev, "sm66_deriv_1d", "sm66_deriv_1d", d12p_sm6_check_deriv_1d);
}

static void
d12p_sm66_deriv_2d(unsigned idx, ID3D12Device *dev)
{
   d12p_sm66_deriv(idx, dev, "sm66_deriv_2d", "sm66_deriv_2d", d12p_sm6_check_deriv_2d);
}

/*
 * sm66_calc_lod：64x64、7 级 R32_FLOAT 纹理（第 i 级全填 i），点采样，六轮各派发一组：
 * 前三轮用 MipLODBias = 0 的采样器，S 取 4、0.5、256；后三轮 S 相同，采样器的
 * MipLODBias = 1。uv = (线程坐标 + 0.5) * S / 64，相邻线程的 uv 差 S/64，乘纹理宽 64 得
 * S 个纹素，几何 LOD 是 log2(S)。
 * 期望：前三轮未截断的 LOD 是 log2(S)，截断到 [0, 6]，点采样的 Sample 取最近的整数级。
 * 后三轮的期望按含偏置的行为取值（D3D 规范没有写明两个查询是否含 MipLODBias）：两个
 * 查询与隐式 LOD 的 Sample 都含偏置，未截断的 LOD 是 log2(S) + 1，截断与取整同前三轮。
 * 纹理放在 UMA 的自定义 L0 堆上经 WriteToSubresource 写入（与 tex_minlod 相同）；不是
 * UMA 架构时打 SKIP。根签名：t0 一张 SRV 表、u0 一张 UAV 表、s0 一张采样器表（每轮
 * 指向两个采样器之一），b0 两个根常量（S 与这一轮的线程起点）。
 */
static void
d12p_sm66_calc_lod(unsigned idx, ID3D12Device *dev)
{
   static const struct d12p_pso_dxil sh = {
      "sm66_calc_lod", d12p_sm6_dxil_sm66_calc_lod, (unsigned)sizeof(d12p_sm6_dxil_sm66_calc_lod),
   };
   /* bias：这一轮用的采样器的 MipLODBias（0 或 1，对应采样器堆的第 0、1 个）；
    * query_bias：两个 LOD 查询的期望里计入的偏置；sample_bias：隐式 LOD 采样的
    * 期望里计入的偏置。后两项按含偏置的行为取值（D3D 规范未写明，属运行时实现）。 */
   static const struct {
      float s;
      float bias;
      float query_bias;
      float sample_bias;
   } rounds[D12P_SM66_LOD_ROUNDS] = {
      { 4.0f, 0.0f, 0.0f, 0.0f },
      { 0.5f, 0.0f, 0.0f, 0.0f },
      { 256.0f, 0.0f, 0.0f, 0.0f },
      { 4.0f, 1.0f, D12P_SM66_LOD_QUERY_BIAS, D12P_SM66_LOD_SAMPLE_BIAS },
      { 0.5f, 1.0f, D12P_SM66_LOD_QUERY_BIAS, D12P_SM66_LOD_SAMPLE_BIAS },
      { 256.0f, 1.0f, D12P_SM66_LOD_QUERY_BIAS, D12P_SM66_LOD_SAMPLE_BIAS },
   };
   struct {
      float s;
      UINT base;
   } data;
   D3D12_FEATURE_DATA_ARCHITECTURE arch;
   D3D12_RESOURCE_DESC tdesc;
   D3D12_DESCRIPTOR_RANGE1 ranges[3];
   D3D12_ROOT_PARAMETER1 params[4];
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   D3D12_SAMPLER_DESC sd;
   D3D12_SHADER_RESOURCE_VIEW_DESC srv;
   D12P_COMPUTE_PASS pass;
   D12P_CMD_RUN exec;
   ID3D12Heap *heap = NULL;
   ID3D12Resource *tex = NULL, *out = NULL, *rb = NULL;
   ID3D12DescriptorHeap *vheap = NULL, *sheap = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   SIZE_T vcpu = 0, scpu = 0;
   UINT64 vgpu = 0, sgpu = 0;
   UINT vinc = 0, sinc = 0;
   UINT64 size = 0ull, align = 0ull;
   const char *stage = "arch";
   const char *rs_stage = "serialize";
   HRESULT hr = S_OK, close_hr = E_FAIL;
   char why[320] = "";
   int ok = 1;

   memset(&pass, 0, sizeof(pass));
   memset(&exec, 0, sizeof(exec));

   {
      D12P_SM6_CAPS caps;

      d12p_sm6_caps(dev, &caps);
      if (FAILED(caps.sm_hr)) {
         snprintf(why, sizeof(why), "stage=shader_model hr=0x%08lx", (unsigned long)caps.sm_hr);
         d12p_test("sm66_calc_lod", 0, why);
         return;
      }
      if (caps.sm < 0x66u) {
         d12p_sm6_skip("sm66_calc_lod", 0x66u, caps.sm);
         return;
      }
   }

   /* 非 UMA 架构上放不了自定义 L0 堆的纹理，打 SKIP 不判定 */
   memset(&arch, 0, sizeof(arch));
   arch.NodeIndex = 0;
   hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_ARCHITECTURE, &arch, (UINT)sizeof(arch));
   printf("D12P-SM6 a%u test=sm66_calc_lod arch_hr=0x%08lx uma=%u\n", idx, (unsigned long)hr,
          (SUCCEEDED(hr) && arch.UMA) ? 1u : 0u);
   if (FAILED(hr)) {
      snprintf(why, sizeof(why), "stage=arch hr=0x%08lx", (unsigned long)hr);
      d12p_test("sm66_calc_lod", 0, why);
      return;
   }
   if (!arch.UMA) {
      d12p_test_skip("sm66_calc_lod", idx, "uma=0");
      return;
   }
   if (!d12p_pso_container_ok(&sh)) {
      d12p_test("sm66_calc_lod", 0, "stage=container object=DXBC field=magic value=none");
      return;
   }

   /* 纹理：自定义 L0、WRITE_BACK 堆上的放置纹理，每级 mip 全填级号 */
   stage = "texture";
   d12p_tex_texture_desc(&tdesc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, D12P_SM66_LOD_W, D12P_SM66_LOD_W, 1,
                         (UINT16)D12P_SM66_LOD_MIPS, DXGI_FORMAT_R32_FLOAT, 1, D3D12_RESOURCE_FLAG_NONE);
   hr = d12p_tex_alloc_info(dev, &tdesc, &size, &align);
   if (SUCCEEDED(hr))
      hr = d12p_tex_cpu_heap(dev, size, align, D3D12_CPU_PAGE_PROPERTY_WRITE_BACK, &heap);
   if (SUCCEEDED(hr))
      hr = d12p_tex_placed_resource(dev, heap, 0, &tdesc, &tex);
   for (unsigned m = 0; SUCCEEDED(hr) && m < D12P_SM66_LOD_MIPS; m++) {
      const UINT w = D12P_SM66_LOD_W >> m;
      float texels[D12P_SM66_LOD_W * D12P_SM66_LOD_W];
      const float value = (float)m;

      for (unsigned t = 0; t < w * w; t++)
         texels[t] = value;
      hr = tex->lpVtbl->WriteToSubresource(tex, m, NULL, texels, w * 4u, w * w * 4u);
   }
   if (FAILED(hr) || tex == NULL)
      goto done;

   /* 输出缓冲与回读缓冲 */
   stage = "buffers";
   hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, (UINT64)D12P_SM66_LOD_OUT * 4u,
                           D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, &out);
   if (SUCCEEDED(hr))
      hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, (UINT64)D12P_SM66_LOD_OUT * 4u,
                              D3D12_RESOURCE_FLAG_NONE, &rb);
   if (FAILED(hr) || out == NULL || rb == NULL)
      goto done;

   /* 描述符：t0 一张 SRV、u0 一张原始 UAV，采样器堆两个点采样器（MipLODBias 0 与 1） */
   stage = "descriptors";
   hr = d12p_bind_create(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 2u,
                         D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, &vheap);
   if (SUCCEEDED(hr))
      hr = d12p_bind_create(dev, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, 2u,
                            D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, &sheap);
   if (FAILED(hr) || vheap == NULL || sheap == NULL)
      goto done;
   d12p_bind_starts(vheap, &vcpu, &vgpu);
   d12p_bind_starts(sheap, &scpu, &sgpu);
   vinc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
   sinc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
   if (vinc == 0u || sinc == 0u) {
      hr = E_FAIL;
      goto done;
   }
   memset(&srv, 0, sizeof(srv));
   srv.Format = DXGI_FORMAT_R32_FLOAT;
   srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
   srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
   srv.Texture2D.MostDetailedMip = 0;
   srv.Texture2D.MipLevels = D12P_SM66_LOD_MIPS;
   dev->lpVtbl->CreateShaderResourceView(dev, tex, &srv, d12p_bind_slot(vcpu, 0u, vinc));
   d12p_compute_uav(dev, out, NULL, DXGI_FORMAT_R32_TYPELESS, 0u, D12P_SM66_LOD_OUT, 0u, 0u,
                    d12p_bind_slot(vcpu, 1u, vinc));
   memset(&sd, 0, sizeof(sd));
   sd.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
   sd.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
   sd.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
   sd.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
   sd.MipLODBias = 0.0f;
   sd.MaxAnisotropy = 1;
   sd.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
   sd.MinLOD = 0.0f;
   sd.MaxLOD = D3D12_FLOAT32_MAX;
   dev->lpVtbl->CreateSampler(dev, &sd, d12p_bind_slot(scpu, 0u, sinc));
   sd.MipLODBias = 1.0f;
   dev->lpVtbl->CreateSampler(dev, &sd, d12p_bind_slot(scpu, 1u, sinc));
   hr = dev->lpVtbl->GetDeviceRemovedReason(dev);
   if (hr != S_OK)
      goto done;

   /* 根签名（t0、u0、s0 各一张表，b0 两个根常量）与管线状态 */
   stage = "root_signature";
   memset(ranges, 0, sizeof(ranges));
   memset(params, 0, sizeof(params));
   memset(&ver, 0, sizeof(ver));
   for (unsigned i = 0; i < 3u; i++) {
      ranges[i].RangeType = i == 0u   ? D3D12_DESCRIPTOR_RANGE_TYPE_SRV
                            : i == 1u ? D3D12_DESCRIPTOR_RANGE_TYPE_UAV
                                      : D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER;
      ranges[i].NumDescriptors = 1;
      ranges[i].BaseShaderRegister = 0;
      ranges[i].RegisterSpace = 0;
      ranges[i].Flags = D3D12_DESCRIPTOR_RANGE_FLAG_NONE;
      ranges[i].OffsetInDescriptorsFromTableStart = 0;
      params[i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
      params[i].DescriptorTable.NumDescriptorRanges = 1;
      params[i].DescriptorTable.pDescriptorRanges = &ranges[i];
      params[i].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
   }
   params[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
   params[3].Constants.ShaderRegister = 0;
   params[3].Constants.RegisterSpace = 0;
   params[3].Constants.Num32BitValues = 2;
   params[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
   ver.Version = D3D_ROOT_SIGNATURE_VERSION_1_1;
   ver.Desc_1_1.NumParameters = 4;
   ver.Desc_1_1.pParameters = params;
   ver.Desc_1_1.NumStaticSamplers = 0;
   ver.Desc_1_1.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;
   hr = d12p_pso_open_rs(dev, &ver, &rs, &rs_stage);
   if (FAILED(hr) || rs == NULL)
      goto done;
   stage = "pso";
   hr = d12p_pso_open_cs(dev, rs, &sh, &pso);
   if (FAILED(hr) || pso == NULL)
      goto done;
   stage = "pass";
   hr = d12p_compute_pass_create(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE, &pass);
   if (FAILED(hr) || pass.list == NULL)
      goto done;

   /* 六轮派发录在同一条命令列表里，每轮改根常量与采样器表 */
   {
      ID3D12GraphicsCommandList *cl = pass.list;
      ID3D12DescriptorHeap *heaps[2] = { vheap, sheap };

      d12p_compute_transition(cl, out, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
      cl->lpVtbl->SetDescriptorHeaps(cl, 2, heaps);
      cl->lpVtbl->SetComputeRootSignature(cl, rs);
      cl->lpVtbl->SetPipelineState(cl, pso);
      cl->lpVtbl->SetComputeRootDescriptorTable(cl, 0, d12p_compute_gpu_slot(vgpu, 0u, vinc));
      cl->lpVtbl->SetComputeRootDescriptorTable(cl, 1, d12p_compute_gpu_slot(vgpu, 1u, vinc));
      for (unsigned r = 0; r < D12P_SM66_LOD_ROUNDS; r++) {
         cl->lpVtbl->SetComputeRootDescriptorTable(
            cl, 2, d12p_compute_gpu_slot(sgpu, rounds[r].bias != 0.0f ? 1u : 0u, sinc));
         data.s = rounds[r].s;
         data.base = r * D12P_SM6_THREADS;
         cl->lpVtbl->SetComputeRoot32BitConstants(cl, 3, 2u, &data, 0u);
         cl->lpVtbl->Dispatch(cl, 1, 1, 1);
      }
      d12p_compute_transition(cl, out, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
      cl->lpVtbl->CopyBufferRegion(cl, rb, 0, out, 0, (UINT64)D12P_SM66_LOD_OUT * 4u);
      close_hr = cl->lpVtbl->Close(cl);
      d12p_cmd_execute_wait(dev, pass.queue, cl, &exec);
   }
   stage = "run";
   if (FAILED(close_hr) || exec.wait != WAIT_OBJECT_0) {
      hr = FAILED(close_hr) ? close_hr : E_FAIL;
      goto done;
   }

   /* 每轮逐个线程比：LOD 两项容差 1/256，Sample 精确 */
   {
      D3D12_RANGE all = { 0, (SIZE_T)((UINT64)D12P_SM66_LOD_OUT * 4u) };
      D3D12_RANGE none = { 0, 0 };
      const UINT32 *p = NULL;

      stage = "read";
      hr = rb->lpVtbl->Map(rb, 0, &all, (void **)&p);
      if (FAILED(hr) || p == NULL)
         goto done;
      for (unsigned r = 0; r < D12P_SM66_LOD_ROUNDS; r++) {
         const float s = rounds[r].s;
         const float last = (float)(D12P_SM66_LOD_MIPS - 1u);
         const float lod = log2f(s) + rounds[r].query_bias;
         const float sample_lod = log2f(s) + rounds[r].sample_bias;
         float clamped = lod < 0.0f ? 0.0f : (lod > last ? last : lod);
         float sample_clamped = sample_lod < 0.0f ? 0.0f : (sample_lod > last ? last : sample_lod);
         float sample;
         UINT32 got[3];

         sample = (float)(UINT32)(sample_clamped + 0.5f);
         for (unsigned c = 0; c < 3u; c++)
            got[c] = p[((UINT64)r * D12P_SM6_THREADS) * 4u + c];
         for (unsigned t = 0; t < D12P_SM6_THREADS; t++) {
            for (unsigned c = 0; c < 3u; c++) {
               const float want = c == 0u ? lod : (c == 1u ? clamped : sample);
               const UINT32 bits = p[((UINT64)r * D12P_SM6_THREADS + t) * 4u + c];
               const int match = c == 2u ? bits == d12p_sm6_f32_bits(want)
                                         : fabsf(d12p_sm6_f32(bits) - want) <= 1.0f / 256.0f;

               if (!match && ok) {
                  ok = 0;
                  snprintf(why, sizeof(why), "round=%u thread=%u field=%s got=%g want=%g", r, t,
                           c == 0u ? "lod_unclamped" : (c == 1u ? "lod_clamped" : "sample"),
                           (double)d12p_sm6_f32(bits), (double)want);
               }
            }
         }
         printf("D12P-SM6 a%u test=sm66_calc_lod round=%u S=%g bias=%g got=%g,%g,%g want=%g,%g,%g\n", idx, r,
                (double)s, (double)rounds[r].bias, (double)d12p_sm6_f32(got[0]), (double)d12p_sm6_f32(got[1]),
                (double)d12p_sm6_f32(got[2]), (double)lod, (double)clamped, (double)sample);
      }
      rb->lpVtbl->Unmap(rb, 0, &none);
   }
   hr = dev->lpVtbl->GetDeviceRemovedReason(dev);
   if (ok && hr != S_OK) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=device field=GetDeviceRemovedReason value=0x%08lx", (unsigned long)hr);
   }
   hr = S_OK;

done:
   if (ok && FAILED(hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=%s rs_stage=%s hr=0x%08lx", stage, rs_stage, (unsigned long)hr);
   }
   d12p_compute_pass_destroy(&pass);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (sheap != NULL)
      sheap->lpVtbl->Release(sheap);
   if (vheap != NULL)
      vheap->lpVtbl->Release(vheap);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (out != NULL)
      out->lpVtbl->Release(out);
   if (tex != NULL)
      tex->lpVtbl->Release(tex);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   d12p_test("sm66_calc_lod", ok, ok ? "" : why);
}

static void
d12p_sm66_pack(unsigned idx, ID3D12Device *dev)
{
   d12p_sm6_item(idx, dev, "sm66_pack", "sm66_pack", 0x66u, 0, 0u, NULL, 0u, 12ull * 4u,
                 d12p_sm6_want_pack);
}

static void
d12p_sm66_helper_cs(unsigned idx, ID3D12Device *dev)
{
   d12p_sm6_item(idx, dev, "sm66_helper_cs", "sm66_helper_cs", 0x66u, 0, 0u, NULL, 0u,
                 (UINT64)D12P_SM6_THREADS * 4u, d12p_sm6_want_helper_cs);
}

static void
d12p_sm66_int64_heap(unsigned idx, ID3D12Device *dev)
{
   static const UINT32 zero[4] = { 0u, 0u, 0u, 0u };

   d12p_sm6_item(idx, dev, "sm66_int64_heap", "sm66_int64_heap", 0x66u, 0, 0u, zero, 4u, 4ull * 4u,
                 d12p_sm6_want_int64_heap);
}

/*
 * ---- 6.7、6.8 各项的公共素材 -----------------------------------------------
 * 计算项的条件是最高着色器模型，部分项另要 OPTIONS14 或 OPTIONS21 的一位能力；能力为假
 * 时打 SKIP 并写出字段名。三项图形项另外要求适配器能到 11_0：适配器最高只到核心级时
 * 运行时在调用驱动之前拒绝图形对象，打 SKIP 写 reason=core_level（与 -gfx 同一判定）。
 */
#define D12P_SM67_MIN 0x67u
#define D12P_SM68_MIN 0x68u

/* sm67_msaa_uav 的纹理：8x8、4 倍；回读缓冲是每个像素四个采样 */
#define D12P_SM67_MSAA_SIZE 8u
#define D12P_SM67_MSAA_SAMPLES 4u
#define D12P_SM67_MSAA_WORDS (D12P_SM67_MSAA_SIZE * D12P_SM67_MSAA_SIZE * D12P_SM67_MSAA_SAMPLES)
/* sm68_cmp 的纹理：64x64、七级；64 个线程各写四个 32 位 */
#define D12P_SM68_CMP_SIZE 64u
#define D12P_SM68_CMP_MIPS 7u
#define D12P_SM68_CMP_OUT (D12P_SM6_THREADS * 4u)
/* 图形项的离屏渲染目标边长：只画一个点或一个满屏三角形，不呈现 */
#define D12P_SM67_RT_SIZE 4u

/* 一项的 SKIP 行：能力位为假 */
static void
d12p_sm6_skip_cap(const char *test, const char *field)
{
   printf("TEST %-12s SKIP reason=cap field=%s value=0\n", test, field);
}

/* 一项的 SKIP 行：这一项要的运行时对象在核心级适配器上被拒绝 */
static void
d12p_sm6_skip_core(const char *test)
{
   printf("TEST %-12s SKIP reason=core_level\n", test);
}

/*
 * 6.7、6.8 各项、6.6 的 sm66_typed_i64_* 三项与 6.0 的 sm60_wave_* 三项的公共开头：
 * 查最高着色器模型，低于 need
 * 时打 SKIP；cap_field 非空时再查一位能力，为假打 SKIP 并写出字段名。返回 1 表示这一项可以运行。
 * 能力查询本身失败时记失败：查不到就不能当作驱动报假，也不能当作通过。
 */
static int
d12p_sm6_begin(ID3D12Device *dev, const char *test, unsigned need, const char *cap_field)
{
   D12P_SM6_CAPS caps;
   char why[192];

   d12p_sm6_caps(dev, &caps);
   if (FAILED(caps.sm_hr)) {
      snprintf(why, sizeof(why), "stage=shader_model hr=0x%08lx", (unsigned long)caps.sm_hr);
      d12p_test(test, 0, why);
      return 0;
   }
   if (caps.sm < need) {
      d12p_sm6_skip(test, need, caps.sm);
      return 0;
   }
   if (cap_field == NULL)
      return 1;
   if (strcmp(cap_field, "AdvancedTextureOpsSupported") == 0) {
      if (FAILED(caps.opt14_hr)) {
         snprintf(why, sizeof(why), "stage=options14 hr=0x%08lx", (unsigned long)caps.opt14_hr);
         d12p_test(test, 0, why);
         return 0;
      }
      if (caps.adv_tex == 0u) {
         d12p_sm6_skip_cap(test, cap_field);
         return 0;
      }
   } else if (strcmp(cap_field, "WriteableMSAATexturesSupported") == 0) {
      if (FAILED(caps.opt14_hr)) {
         snprintf(why, sizeof(why), "stage=options14 hr=0x%08lx", (unsigned long)caps.opt14_hr);
         d12p_test(test, 0, why);
         return 0;
      }
      if (caps.writeable_msaa == 0u) {
         d12p_sm6_skip_cap(test, cap_field);
         return 0;
      }
   } else if (strcmp(cap_field, "SampleCmpGradientAndBiasSupported") == 0) {
      if (FAILED(caps.opt21_hr)) {
         snprintf(why, sizeof(why), "stage=options21 hr=0x%08lx", (unsigned long)caps.opt21_hr);
         d12p_test(test, 0, why);
         return 0;
      }
      if (caps.cmp_grad_bias == 0u) {
         d12p_sm6_skip_cap(test, cap_field);
         return 0;
      }
   } else if (strcmp(cap_field, "WaveOps") == 0) {
      if (FAILED(caps.opt1_hr)) {
         snprintf(why, sizeof(why), "stage=options1 hr=0x%08lx", (unsigned long)caps.opt1_hr);
         d12p_test(test, 0, why);
         return 0;
      }
      if (caps.wave_ops == 0u) {
         d12p_sm6_skip_cap(test, cap_field);
         return 0;
      }
   } else if (strcmp(cap_field, "AtomicInt64OnTypedResourceSupported") == 0) {
      if (FAILED(caps.opt9_hr)) {
         snprintf(why, sizeof(why), "stage=options9 hr=0x%08lx", (unsigned long)caps.opt9_hr);
         d12p_test(test, 0, why);
         return 0;
      }
      if (caps.int64_typed == 0u) {
         d12p_sm6_skip_cap(test, cap_field);
         return 0;
      }
   } else if (strcmp(cap_field, "BarycentricsSupported") == 0) {
      if (FAILED(caps.opt3_hr)) {
         snprintf(why, sizeof(why), "stage=options3 hr=0x%08lx", (unsigned long)caps.opt3_hr);
         d12p_test(test, 0, why);
         return 0;
      }
      if (caps.bary == 0u) {
         d12p_sm6_skip_cap(test, cap_field);
         return 0;
      }
   } else if (strcmp(cap_field, "Int64ShaderOps") == 0) {
      if (FAILED(caps.opt1_hr)) {
         snprintf(why, sizeof(why), "stage=options1 hr=0x%08lx", (unsigned long)caps.opt1_hr);
         d12p_test(test, 0, why);
         return 0;
      }
      if (caps.int64_shader == 0u) {
         d12p_sm6_skip_cap(test, cap_field);
         return 0;
      }
   }
   return 1;
}

/*
 * 纹理项与图形项的前置判定：这两类要运行时建采样器堆、RTV 堆，纹理项的根签名里还有
 * 采样器范围。适配器最高只到核心级时运行时在调用驱动之前拒绝这三样（见
 * docs\d3d12\testing\probe-compute\README.md 的"核心级设备上运行时多出的校验"），打 SKIP
 * 写 reason=core_level。判的是适配器
 * 的最高等级，不是建设备时请求的等级。给了 -core 时同样打 SKIP。
 */
static int
d12p_sm6_level_begin(ID3D12Device *dev, const char *test)
{
   D12P_DEVCAPS dc;

   d12p_devcaps(dev, &dc);
   if (d12p_caps_core_only(&dc)) {
      d12p_sm6_skip_core(test);
      return 0;
   }
   return 1;
}

/*
 * sm67_quad_vote 的期望掩码。四元组是四个连续线程：线程下标 4m～4m+3 一组；
 * condA = (gi % 5 == 0)、condB = (gi < 32)。which 取 0 是 condA 的 QuadAny、1 是
 * condA 的 QuadAll、2 是 condB 的 QuadAny、3 是 condB 的 QuadAll。掩码第 gi 位是
 * 该线程拿到的取值。
 */
static UINT64
d12p_sm6_want_quad_vote(unsigned which)
{
   UINT64 mask = 0;

   for (unsigned q = 0; q < D12P_SM6_THREADS; q += 4u) {
      int any = 0, all = 1;

      for (unsigned k = 0; k < 4u; k++) {
         const unsigned gi = q + k;
         const int v = which < 2u ? (gi % 5u == 0u) : (gi < 32u);

         any |= v;
         all &= v;
      }
      if ((which & 1u) != 0u) {
         if (all == 0)
            continue;
      } else if (any == 0) {
         continue;
      }
      for (unsigned k = 0; k < 4u; k++)
         mask |= 1ull << (q + k);
   }
   return mask;
}

/*
 * sm67_quad_vote 的核对：每线程四个双字，必须是 0 或 1；按线程下标拼成四个 64 位掩码，
 * 与按公式算出的掩码比。打印四个掩码供开发板判读。
 */
static int
d12p_sm6_check_quad_vote(unsigned idx, const char *test, const UINT32 *words, UINT64 n, char *why, size_t whysz)
{
   static const char *const names[4] = { "anyA", "allA", "anyB", "allB" };
   UINT64 got[4] = { 0ull, 0ull, 0ull, 0ull };
   char detail[192] = "";
   int ok = 1;

   if (n < (UINT64)D12P_SM6_THREADS * 4u) {
      snprintf(why, whysz, "field=dwords got=%llu want=%llu", (unsigned long long)n,
               (unsigned long long)((UINT64)D12P_SM6_THREADS * 4u));
      return 0;
   }
   for (unsigned gi = 0; gi < D12P_SM6_THREADS; gi++) {
      for (unsigned c = 0; c < 4u; c++) {
         const UINT32 v = words[gi * 4u + c];

         if (v > 1u && ok) {
            ok = 0;
            snprintf(detail, sizeof(detail), "index=%u field=%s got=%lu want=0|1", gi * 4u + c, names[c],
                     (unsigned long)v);
         }
         if (v != 0u)
            got[c] |= 1ull << gi;
      }
   }
   for (unsigned c = 0; c < 4u; c++) {
      const UINT64 want = d12p_sm6_want_quad_vote(c);

      if (got[c] != want && ok) {
         ok = 0;
         snprintf(detail, sizeof(detail), "field=%s got=0x%016llx want=0x%016llx", names[c],
                  (unsigned long long)got[c], (unsigned long long)want);
      }
   }

   printf("D12P-SM6 a%u test=%s anyA=0x%016llx allA=0x%016llx anyB=0x%016llx allB=0x%016llx\n", idx, test,
          (unsigned long long)got[0], (unsigned long long)got[1], (unsigned long long)got[2],
          (unsigned long long)got[3]);
   if (!ok)
      snprintf(why, whysz, "%s", detail);
   return ok;
}

/*
 * 6.7、6.8 的纹理项共用一份根签名：t0 一张 SRV 表；u0 与 u1 一张两个描述符的
 * UAV 表；从 s0 起一张 nsamplers 个描述符的采样器表；b0 四个根常量。没有用到的表照样在
 * 根签名里，各项换了着色器只换管线状态。nsamplers 取 2 的项（sm68_cmp_sampler_bias 要用
 * 带偏置的比较采样器与普通点采样器各一个）由调用方填第二个描述符。stage 写出失败的一步。
 */
static HRESULT
d12p_sm6_tex_open(ID3D12Device *dev, const char *shader, unsigned nsamplers, ID3D12RootSignature **rs,
                  ID3D12PipelineState **pso, const char **stage)
{
   const struct d12p_pso_dxil *sh = d12p_sm6_find(shader);
   D3D12_DESCRIPTOR_RANGE1 ranges[3];
   D3D12_ROOT_PARAMETER1 params[4];
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   HRESULT hr;

   *rs = NULL;
   *pso = NULL;
   *stage = "container";
   if (!d12p_pso_container_ok(sh))
      return E_FAIL;
   memset(ranges, 0, sizeof(ranges));
   memset(params, 0, sizeof(params));
   ranges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
   ranges[0].NumDescriptors = 1;
   ranges[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
   ranges[1].NumDescriptors = 2;
   ranges[2].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER;
   ranges[2].NumDescriptors = nsamplers;
   for (unsigned i = 0; i < 3u; i++) {
      ranges[i].BaseShaderRegister = 0;
      ranges[i].RegisterSpace = 0;
      ranges[i].Flags = D3D12_DESCRIPTOR_RANGE_FLAG_NONE;
      ranges[i].OffsetInDescriptorsFromTableStart = 0;
      params[i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
      params[i].DescriptorTable.NumDescriptorRanges = 1;
      params[i].DescriptorTable.pDescriptorRanges = &ranges[i];
      params[i].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
   }
   params[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
   params[3].Constants.ShaderRegister = 0;
   params[3].Constants.RegisterSpace = 0;
   params[3].Constants.Num32BitValues = 4;
   params[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
   memset(&ver, 0, sizeof(ver));
   ver.Version = D3D_ROOT_SIGNATURE_VERSION_1_1;
   ver.Desc_1_1.NumParameters = 4;
   ver.Desc_1_1.pParameters = params;
   ver.Desc_1_1.NumStaticSamplers = 0;
   ver.Desc_1_1.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;
   *stage = "serialize";
   hr = d12p_pso_open_rs(dev, &ver, rs, stage);
   if (FAILED(hr) || *rs == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   *stage = "pso";
   hr = d12p_pso_open_cs(dev, *rs, sh, pso);
   if (FAILED(hr) || *pso == NULL) {
      (*rs)->lpVtbl->Release(*rs);
      *rs = NULL;
      return FAILED(hr) ? hr : E_FAIL;
   }
   return hr;
}

/*
 * 一张二维纹理，每一级按 fill 写出图样，经一块上传缓冲与 CopyTextureRegion 拷进去，
 * 录在调用方的命令列表里。录完纹理处于 NON_PIXEL_SHADER_RESOURCE（计算着色器读）。
 * fill(mip, x, y) 返回该纹素的 32 位值；本函数只用于每纹素 32 位的格式。
 * 上传缓冲经 upload 交出：命令列表引用它，要活到执行之后。
 */
static HRESULT
d12p_sm6_tex_upload(ID3D12Device *dev, ID3D12GraphicsCommandList *cl, const D3D12_RESOURCE_DESC *desc,
                    UINT32 (*fill)(unsigned mip, unsigned x, unsigned y), ID3D12Resource **out,
                    ID3D12Resource **upload)
{
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp[8];
   UINT rows[8];
   UINT64 total = 0;
   D3D12_RANGE written;
   ID3D12Resource *tex = NULL;
   const unsigned nmips = (unsigned)desc->MipLevels;
   void *p = NULL;
   HRESULT hr;

   *out = NULL;
   *upload = NULL;
   if (nmips > 8u)
      return E_INVALIDARG;
   memset(fp, 0, sizeof(fp));
   memset(rows, 0, sizeof(rows));
   hr = d12p_tex_committed(dev, desc, &tex);
   if (FAILED(hr) || tex == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   dev->lpVtbl->GetCopyableFootprints(dev, desc, 0, nmips, 0, fp, rows, NULL, &total);
   if (total == 0)
      hr = E_FAIL;
   if (SUCCEEDED(hr))
      hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, total, D3D12_RESOURCE_FLAG_NONE, upload);
   if (SUCCEEDED(hr) && *upload == NULL)
      hr = E_FAIL;
   if (SUCCEEDED(hr)) {
      written.Begin = 0;
      written.End = (SIZE_T)total;
      hr = (*upload)->lpVtbl->Map(*upload, 0, &written, &p);
   }
   if (SUCCEEDED(hr) && p == NULL)
      hr = E_FAIL;
   if (SUCCEEDED(hr)) {
      memset(p, 0, (size_t)total);
      for (unsigned m = 0; m < nmips; m++) {
         const unsigned w = fp[m].Footprint.Width;
         const unsigned h = fp[m].Footprint.Height;

         for (unsigned y = 0; y < h; y++) {
            UINT32 *row =
                (UINT32 *)((unsigned char *)p + (size_t)fp[m].Offset + (size_t)y * fp[m].Footprint.RowPitch);

            for (unsigned x = 0; x < w; x++)
               row[x] = fill(m, x, y);
         }
      }
      (*upload)->lpVtbl->Unmap(*upload, 0, NULL);
   }
   if (SUCCEEDED(hr)) {
      d12p_compute_transition(cl, tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
      for (unsigned m = 0; m < nmips; m++) {
         D3D12_TEXTURE_COPY_LOCATION src, dst;

         memset(&src, 0, sizeof(src));
         src.pResource = *upload;
         src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
         src.PlacedFootprint = fp[m];
         memset(&dst, 0, sizeof(dst));
         dst.pResource = tex;
         dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
         dst.SubresourceIndex = m;
         cl->lpVtbl->CopyTextureRegion(cl, &dst, 0, 0, 0, &src, NULL);
      }
      d12p_compute_transition(cl, tex, D3D12_RESOURCE_STATE_COPY_DEST,
                              D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
   }
   if (FAILED(hr)) {
      if (*upload != NULL) {
         (*upload)->lpVtbl->Release(*upload);
         *upload = NULL;
      }
      tex->lpVtbl->Release(tex);
      return hr;
   }
   *out = tex;
   return S_OK;
}

/*
 * 与 d12p_sm6_tex_upload 相同，用于每纹素 64 位的二维纹理（sm67_raw_gather64 的
 * R32G32_UINT）：fill 返回该纹素的 64 位原值，按小端的低、高两个 32 位写进上传缓冲。
 */
static HRESULT
d12p_sm6_tex_upload_u64(ID3D12Device *dev, ID3D12GraphicsCommandList *cl, const D3D12_RESOURCE_DESC *desc,
                        UINT64 (*fill)(unsigned mip, unsigned x, unsigned y), ID3D12Resource **out,
                        ID3D12Resource **upload)
{
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp[8];
   UINT rows[8];
   UINT64 total = 0;
   D3D12_RANGE written;
   ID3D12Resource *tex = NULL;
   const unsigned nmips = (unsigned)desc->MipLevels;
   void *p = NULL;
   HRESULT hr;

   *out = NULL;
   *upload = NULL;
   if (nmips > 8u)
      return E_INVALIDARG;
   memset(fp, 0, sizeof(fp));
   memset(rows, 0, sizeof(rows));
   hr = d12p_tex_committed(dev, desc, &tex);
   if (FAILED(hr) || tex == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   dev->lpVtbl->GetCopyableFootprints(dev, desc, 0, nmips, 0, fp, rows, NULL, &total);
   if (total == 0)
      hr = E_FAIL;
   if (SUCCEEDED(hr))
      hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, total, D3D12_RESOURCE_FLAG_NONE, upload);
   if (SUCCEEDED(hr) && *upload == NULL)
      hr = E_FAIL;
   if (SUCCEEDED(hr)) {
      written.Begin = 0;
      written.End = (SIZE_T)total;
      hr = (*upload)->lpVtbl->Map(*upload, 0, &written, &p);
   }
   if (SUCCEEDED(hr) && p == NULL)
      hr = E_FAIL;
   if (SUCCEEDED(hr)) {
      memset(p, 0, (size_t)total);
      for (unsigned m = 0; m < nmips; m++) {
         const unsigned w = fp[m].Footprint.Width;
         const unsigned h = fp[m].Footprint.Height;

         for (unsigned y = 0; y < h; y++) {
            UINT32 *row =
                (UINT32 *)((unsigned char *)p + (size_t)fp[m].Offset + (size_t)y * fp[m].Footprint.RowPitch);

            for (unsigned x = 0; x < w; x++) {
               const UINT64 v = fill(m, x, y);

               row[x * 2u + 0u] = (UINT32)v;
               row[x * 2u + 1u] = (UINT32)(v >> 32);
            }
         }
      }
      (*upload)->lpVtbl->Unmap(*upload, 0, NULL);
   }
   if (SUCCEEDED(hr)) {
      d12p_compute_transition(cl, tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
      for (unsigned m = 0; m < nmips; m++) {
         D3D12_TEXTURE_COPY_LOCATION src, dst;

         memset(&src, 0, sizeof(src));
         src.pResource = *upload;
         src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
         src.PlacedFootprint = fp[m];
         memset(&dst, 0, sizeof(dst));
         dst.pResource = tex;
         dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
         dst.SubresourceIndex = m;
         cl->lpVtbl->CopyTextureRegion(cl, &dst, 0, 0, 0, &src, NULL);
      }
      d12p_compute_transition(cl, tex, D3D12_RESOURCE_STATE_COPY_DEST,
                              D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
   }
   if (FAILED(hr)) {
      if (*upload != NULL) {
         (*upload)->lpVtbl->Release(*upload);
         *upload = NULL;
      }
      tex->lpVtbl->Release(tex);
      return hr;
   }
   *out = tex;
   return S_OK;
}

/*
 * 纹理项共用的对象：一次计算派发、输出缓冲与其回读缓冲、描述符堆（槽 0 是 t0、槽 1
 * 与 2 是 u0 与 u1，槽 3 备用：同一张纹理先写后读的项把读用的 SRV 放在这里，第二次
 * 派发前把 t0 一张表改指过来）、采样器堆（槽 0 是 s0）、根签名与管线状态。begin 建出这些对象，
 * 调用方录复制与派发，finish 执行并把回读拷进调用方的数组，end 全部释放。
 */
typedef struct D12P_SM6_TEX {
   D12P_COMPUTE_PASS pass;
   ID3D12DescriptorHeap *heap;
   ID3D12DescriptorHeap *shp;
   SIZE_T cpu;
   SIZE_T shcpu;
   UINT64 gpu;
   UINT64 shgpu;
   UINT inc;
   UINT sinc;
   ID3D12RootSignature *rs;
   ID3D12PipelineState *pso;
   ID3D12Resource *out;
   ID3D12Resource *rb;
   ID3D12Resource *upload; /* 纹理图样的上传缓冲，命令列表引用它，执行之后才释放 */
   UINT64 out_bytes;
} D12P_SM6_TEX;

/* 一个点过滤、钳制寻址的采样器，写进槽 0 */
static void
d12p_sm6_tex_point_sampler(ID3D12Device *dev, D12P_SM6_TEX *t)
{
   D3D12_SAMPLER_DESC sd;

   memset(&sd, 0, sizeof(sd));
   sd.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
   sd.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
   sd.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
   sd.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
   sd.MipLODBias = 0.0f;
   sd.MaxAnisotropy = 1;
   sd.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
   sd.MinLOD = 0.0f;
   sd.MaxLOD = D3D12_FLOAT32_MAX;
   dev->lpVtbl->CreateSampler(dev, &sd, d12p_bind_slot(t->shcpu, 0u, t->sinc));
}

/* 输出下标 1 处的 u1 先放一个合法的占位视图（同一个输出缓冲的原始 UAV），各项只在
 * 用到 u1 时覆盖它。 */
static void
d12p_sm6_tex_placeholder(ID3D12Device *dev, D12P_SM6_TEX *t)
{
   d12p_compute_uav(dev, t->out, NULL, DXGI_FORMAT_R32_TYPELESS, 0u, 1u, 0u, 0u,
                    d12p_bind_slot(t->cpu, 2u, t->inc));
}

static HRESULT
d12p_sm6_tex_begin_n(ID3D12Device *dev, const char *shader, UINT64 out_bytes, unsigned nsamplers, D12P_SM6_TEX *t,
                     const char **stage)
{
   HRESULT hr;

   memset(t, 0, sizeof(*t));
   *stage = "pass";
   hr = d12p_compute_pass_create(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE, &t->pass);
   if (FAILED(hr) || t->pass.list == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   *stage = "buffers";
   t->out_bytes = out_bytes;
   hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, out_bytes, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                           &t->out);
   if (SUCCEEDED(hr))
      hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, out_bytes, D3D12_RESOURCE_FLAG_NONE, &t->rb);
   if (FAILED(hr) || t->out == NULL || t->rb == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   *stage = "heap";
   hr = d12p_bind_create(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 4u, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE,
                         &t->heap);
   if (SUCCEEDED(hr))
      hr = d12p_bind_create(dev, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, nsamplers, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE,
                            &t->shp);
   if (FAILED(hr) || t->heap == NULL || t->shp == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   d12p_bind_starts(t->heap, &t->cpu, &t->gpu);
   d12p_bind_starts(t->shp, &t->shcpu, &t->shgpu);
   t->inc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
   t->sinc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
   if (t->inc == 0u || t->sinc == 0u)
      return E_FAIL;
   d12p_compute_uav(dev, t->out, NULL, DXGI_FORMAT_R32_TYPELESS, 0u, (unsigned)(out_bytes / 4u), 0u, 0u,
                    d12p_bind_slot(t->cpu, 1u, t->inc));
   d12p_sm6_tex_placeholder(dev, t);
   d12p_sm6_tex_point_sampler(dev, t);
   *stage = "rs";
   hr = d12p_sm6_tex_open(dev, shader, nsamplers, &t->rs, &t->pso, stage);
   return (FAILED(hr) || t->rs == NULL || t->pso == NULL) ? (FAILED(hr) ? hr : E_FAIL) : S_OK;
}

/* 一个采样器描述符的项（其余各纹理项）：采样器堆只建一个槽 */
static HRESULT
d12p_sm6_tex_begin(ID3D12Device *dev, const char *shader, UINT64 out_bytes, D12P_SM6_TEX *t, const char **stage)
{
   return d12p_sm6_tex_begin_n(dev, shader, out_bytes, 1u, t, stage);
}

/* 一次派发的前半段：设根签名、管线状态、堆与三张表，再设四个根常量。 */
static void
d12p_sm6_tex_bind(ID3D12GraphicsCommandList *cl, const D12P_SM6_TEX *t, const UINT32 consts[4])
{
   ID3D12DescriptorHeap *heaps[2] = { t->heap, t->shp };

   cl->lpVtbl->SetDescriptorHeaps(cl, 2, heaps);
   cl->lpVtbl->SetComputeRootSignature(cl, t->rs);
   cl->lpVtbl->SetPipelineState(cl, t->pso);
   cl->lpVtbl->SetComputeRootDescriptorTable(cl, 0, d12p_compute_gpu_slot(t->gpu, 0u, t->inc));
   cl->lpVtbl->SetComputeRootDescriptorTable(cl, 1, d12p_compute_gpu_slot(t->gpu, 1u, t->inc));
   cl->lpVtbl->SetComputeRootDescriptorTable(cl, 2, d12p_compute_gpu_slot(t->shgpu, 0u, t->sinc));
   cl->lpVtbl->SetComputeRoot32BitConstants(cl, 3, 4u, consts, 0u);
}

/* 派发、执行并把回读拷进 dst 的 nwords 个双字。返回 1 = 拿到回读。 */
static int
d12p_sm6_tex_finish(unsigned idx, const char *test, ID3D12Device *dev, D12P_SM6_TEX *t, UINT32 *dst, UINT64 nwords,
                    char *why, size_t whysz)
{
   ID3D12GraphicsCommandList *cl = t->pass.list;
   D12P_CMD_RUN exec;
   D3D12_RANGE all, none;
   HRESULT close_hr;
   HRESULT hr;
   void *p = NULL;
   UINT64 n;

   d12p_compute_transition(cl, t->out, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
   cl->lpVtbl->CopyBufferRegion(cl, t->rb, 0, t->out, 0, t->out_bytes);
   close_hr = cl->lpVtbl->Close(cl);
   memset(&exec, 0, sizeof(exec));
   d12p_cmd_execute_wait(dev, t->pass.queue, cl, &exec);
   printf("D12P-SM6 a%u test=%s stage=run close_hr=0x%08lx fence_hr=0x%08lx wait=%lu\n", idx, test,
          (unsigned long)close_hr, (unsigned long)exec.fence_hr, (unsigned long)exec.wait);
   if (FAILED(close_hr)) {
      snprintf(why, whysz, "stage=close hr=0x%08lx", (unsigned long)close_hr);
      return 0;
   }
   if (exec.wait != WAIT_OBJECT_0) {
      snprintf(why, whysz, "stage=wait wait=%lu fence_hr=0x%08lx", (unsigned long)exec.wait,
               (unsigned long)exec.fence_hr);
      return 0;
   }
   n = t->out_bytes / 4u;
   if (n > nwords)
      n = nwords;
   all.Begin = 0;
   all.End = (SIZE_T)(n * 4u);
   none.Begin = 0;
   none.End = 0;
   hr = t->rb->lpVtbl->Map(t->rb, 0, &all, &p);
   if (FAILED(hr) || p == NULL) {
      snprintf(why, whysz, "stage=map hr=0x%08lx", (unsigned long)hr);
      return 0;
   }
   memcpy(dst, p, (size_t)(n * 4u));
   t->rb->lpVtbl->Unmap(t->rb, 0, &none);
   return 1;
}

static void
d12p_sm6_tex_end(D12P_SM6_TEX *t)
{
   if (t->pso != NULL)
      t->pso->lpVtbl->Release(t->pso);
   if (t->rs != NULL)
      t->rs->lpVtbl->Release(t->rs);
   if (t->shp != NULL)
      t->shp->lpVtbl->Release(t->shp);
   if (t->heap != NULL)
      t->heap->lpVtbl->Release(t->heap);
   if (t->rb != NULL)
      t->rb->lpVtbl->Release(t->rb);
   if (t->upload != NULL)
      t->upload->lpVtbl->Release(t->upload);
   if (t->out != NULL)
      t->out->lpVtbl->Release(t->out);
   d12p_compute_pass_destroy(&t->pass);
   memset(t, 0, sizeof(*t));
}

/* 二维纹理的 SRV（t0 一张表里的第一个描述符） */
static void
d12p_sm6_srv_tex2d(ID3D12Device *dev, ID3D12Resource *res, DXGI_FORMAT format, unsigned mips,
                   D3D12_CPU_DESCRIPTOR_HANDLE slot)
{
   D3D12_SHADER_RESOURCE_VIEW_DESC srv;

   memset(&srv, 0, sizeof(srv));
   srv.Format = format;
   srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
   srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
   srv.Texture2D.MostDetailedMip = 0;
   srv.Texture2D.MipLevels = mips;
   dev->lpVtbl->CreateShaderResourceView(dev, res, &srv, slot);
}

/* 多重采样二维纹理的 SRV：采样数由资源本身决定，描述里不填 */
static void
d12p_sm6_srv_tex2dms(ID3D12Device *dev, ID3D12Resource *res, DXGI_FORMAT format, D3D12_CPU_DESCRIPTOR_HANDLE slot)
{
   D3D12_SHADER_RESOURCE_VIEW_DESC srv;

   memset(&srv, 0, sizeof(srv));
   srv.Format = format;
   srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DMS;
   srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
   dev->lpVtbl->CreateShaderResourceView(dev, res, &srv, slot);
}

/* 多重采样二维纹理的 UAV（u1 一张表的第二个描述符） */
static void
d12p_sm6_uav_tex2dms(ID3D12Device *dev, ID3D12Resource *res, DXGI_FORMAT format, D3D12_CPU_DESCRIPTOR_HANDLE slot)
{
   D3D12_UNORDERED_ACCESS_VIEW_DESC uav;

   memset(&uav, 0, sizeof(uav));
   uav.Format = format;
   uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2DMS;
   dev->lpVtbl->CreateUnorderedAccessView(dev, res, NULL, &uav, slot);
}

/*
 * 整数边框色的采样器：点过滤、三个方向都寻址 BORDER，边框色是
 * (0xdead, 0xbeef, 0xcafe, 0xf00d)。写进采样器的槽 0。
 * 整数边框色要 D3D12_SAMPLER_DESC2 的 Flags 与 UintBorderColor，经 ID3D12Device11 的
 * CreateSampler2 建；取不到这个接口时返回它失败的 hr，这一项记失败。
 */
static HRESULT
d12p_sm6_uint_border_sampler(ID3D12Device *dev, D12P_SM6_TEX *t)
{
   ID3D12Device11 *dev11 = NULL;
   D3D12_SAMPLER_DESC2 sd2;
   HRESULT hr;

   hr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D12Device11, (void **)&dev11);
   if (FAILED(hr) || dev11 == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   memset(&sd2, 0, sizeof(sd2));
   sd2.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
   sd2.AddressU = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
   sd2.AddressV = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
   sd2.AddressW = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
   sd2.MipLODBias = 0.0f;
   sd2.MaxAnisotropy = 1;
   sd2.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
   sd2.UintBorderColor[0] = 0xdeadu;
   sd2.UintBorderColor[1] = 0xbeefu;
   sd2.UintBorderColor[2] = 0xcafeu;
   sd2.UintBorderColor[3] = 0xf00du;
   sd2.MinLOD = 0.0f;
   sd2.MaxLOD = D3D12_FLOAT32_MAX;
   sd2.Flags = D3D12_SAMPLER_FLAG_UINT_BORDER_COLOR;
   dev11->lpVtbl->CreateSampler2(dev11, &sd2, d12p_bind_slot(t->shcpu, 0u, t->sinc));
   dev11->lpVtbl->Release(dev11);
   return S_OK;
}

/* sm67_raw_gather 的期望：左下、右下、右上、左上的次序，(1,2)、(2,2)、(2,1)、(1,1) */
static UINT32
d12p_sm6_want_raw_gather(UINT64 i)
{
   static const unsigned xy[4][2] = { { 1u, 2u }, { 2u, 2u }, { 2u, 1u }, { 1u, 1u } };

   if (i >= 4u)
      return 0u;
   return 0x200u + xy[i][1] * 4u + xy[i][0];
}

/*
 * ---- 6.7、6.8 的图形项：离屏渲染目标与读回 ---------------------------------
 * 两项只画进 4x4 的离屏渲染目标：sm67_helper_ps 画点列表的一个点，落在像素 (0, 0)；
 * sm68_start_vertex 画一个满屏三角形。不建交换链、不提交呈现命令，屏幕上没有画面。
 */
typedef struct D12P_SM67_RT {
   ID3D12Resource *tex;
   ID3D12DescriptorHeap *rtv_heap;
   D3D12_CPU_DESCRIPTOR_HANDLE rtv;
   ID3D12Resource *rb;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp;
   UINT rows;
   UINT64 total;
} D12P_SM67_RT;

/* 两项图形项的清除颜色：判定里"未覆盖的像素保持 0"依赖这个值 */
static const float d12p_sm67_rt_clear[4] = { 0.0f, 0.0f, 0.0f, 0.0f };

/* 渲染目标在默认堆上建，并把清除颜色作为优化清除值交给运行时：建资源时不给清除值，
 * 调试层在 ClearRenderTargetView 上报警告 820（清除较慢，但结果不变）。 */
static HRESULT
d12p_sm67_rt_create(ID3D12Device *dev, DXGI_FORMAT format, D12P_SM67_RT *t, const char **stage)
{
   D3D12_RESOURCE_DESC desc;
   D3D12_HEAP_PROPERTIES props;
   D3D12_CLEAR_VALUE cv;
   UINT inc;
   HRESULT hr;

   memset(t, 0, sizeof(*t));
   *stage = "texture";
   d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, D12P_SM67_RT_SIZE, D12P_SM67_RT_SIZE, 1, 1,
                         format, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
   memset(&props, 0, sizeof(props));
   props.Type = D3D12_HEAP_TYPE_DEFAULT;
   props.CreationNodeMask = 1;
   props.VisibleNodeMask = 1;
   memset(&cv, 0, sizeof(cv));
   cv.Format = format;
   memcpy(cv.Color, d12p_sm67_rt_clear, sizeof(cv.Color));
   hr = dev->lpVtbl->CreateCommittedResource(dev, &props, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COMMON,
                                             &cv, &IID_ID3D12Resource, (void **)&t->tex);
   if (FAILED(hr) || t->tex == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   *stage = "footprint";
   dev->lpVtbl->GetCopyableFootprints(dev, &desc, 0, 1, 0, &t->fp, &t->rows, NULL, &t->total);
   if (t->total == 0 || t->rows == 0)
      return E_FAIL;
   *stage = "readback";
   hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, t->total, D3D12_RESOURCE_FLAG_NONE, &t->rb);
   if (FAILED(hr) || t->rb == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   *stage = "rtv_heap";
   hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, &t->rtv_heap);
   if (FAILED(hr) || t->rtv_heap == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   inc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
   t->rtv = d12p_tex_desc_slot(t->rtv_heap, 0, inc);
   dev->lpVtbl->CreateRenderTargetView(dev, t->tex, NULL, t->rtv);
   *stage = "ok";
   return S_OK;
}

static void
d12p_sm67_rt_destroy(D12P_SM67_RT *t)
{
   if (t->rb != NULL)
      t->rb->lpVtbl->Release(t->rb);
   if (t->rtv_heap != NULL)
      t->rtv_heap->lpVtbl->Release(t->rtv_heap);
   if (t->tex != NULL)
      t->tex->lpVtbl->Release(t->tex);
   memset(t, 0, sizeof(*t));
}

/* 渲染目标从 COMMON 转到 RENDER_TARGET，设为唯一的渲染目标并按建资源时的清除值清除，
 * 视口与裁剪框都是整张 4x4 */
static void
d12p_sm67_rt_begin(ID3D12GraphicsCommandList *cl, D12P_SM67_RT *t)
{
   d12p_compute_transition(cl, t->tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
   cl->lpVtbl->OMSetRenderTargets(cl, 1, &t->rtv, FALSE, NULL);
   cl->lpVtbl->ClearRenderTargetView(cl, t->rtv, d12p_sm67_rt_clear, 0, NULL);
   d12p_draw_viewport(cl, 0.0f, 0.0f, (float)D12P_SM67_RT_SIZE, (float)D12P_SM67_RT_SIZE);
   d12p_draw_scissor(cl, 0, 0, (LONG)D12P_SM67_RT_SIZE, (LONG)D12P_SM67_RT_SIZE);
}

/* 两项图形项的管线状态：一个渲染目标、不绑深度模板视图、单样本、不剔除。深度测试关闭：
 * d12p_gfx_create 缺省的深度模板状态开着深度测试，而 DSVFormat 是 UNKNOWN，两者不一致
 * 时调试层在 CreateGraphicsPipelineState 上报警告 680。像素着色器只写 SV_Target。 */
static HRESULT
d12p_sm67_gfx_pso(ID3D12Device *dev, ID3D12RootSignature *rs, const struct d12p_pso_dxil *vs,
                  const struct d12p_pso_dxil *ps, D3D12_PRIMITIVE_TOPOLOGY_TYPE topo, DXGI_FORMAT fmt,
                  ID3D12PipelineState **pso)
{
   D12P_GFX_DESC pd;
   D3D12_RASTERIZER_DESC rast;
   D3D12_DEPTH_STENCIL_DESC ds;
   HRESULT hr;

   memset(&rast, 0, sizeof(rast));
   rast.FillMode = D3D12_FILL_MODE_SOLID;
   rast.CullMode = D3D12_CULL_MODE_NONE;
   rast.FrontCounterClockwise = FALSE;
   rast.DepthClipEnable = TRUE;
   d12p_gfx_default_depth_stencil(&ds);
   ds.DepthEnable = FALSE;
   ds.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
   memset(&pd, 0, sizeof(pd));
   pd.vs = vs;
   pd.ps = ps;
   pd.rast = &rast;
   pd.ds = &ds;
   pd.topo = topo;
   pd.sample_mask = 0xffffffffu;
   pd.nrt = 1;
   pd.rtv = &fmt;
   pd.dsv = DXGI_FORMAT_UNKNOWN;
   pd.node_mask = 0;
   pd.sample_count = 1;
   hr = d12p_gfx_create(dev, rs, &pd, pso);
   if (SUCCEEDED(hr) && *pso == NULL)
      hr = E_FAIL;
   return hr;
}

/* 渲染目标从 RENDER_TARGET 转到 COPY_SOURCE，整张拷进回读缓冲 */
static void
d12p_sm67_rt_copy(ID3D12GraphicsCommandList *cl, D12P_SM67_RT *t)
{
   D3D12_TEXTURE_COPY_LOCATION dst, src;

   d12p_compute_transition(cl, t->tex, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
   memset(&dst, 0, sizeof(dst));
   dst.pResource = t->rb;
   dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
   dst.PlacedFootprint = t->fp;
   memset(&src, 0, sizeof(src));
   src.pResource = t->tex;
   src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
   src.SubresourceIndex = 0;
   cl->lpVtbl->CopyTextureRegion(cl, &dst, 0, 0, 0, &src, NULL);
}

/* 把整张 4x4 的四个通道拷进 dst：下标是 (y * 4 + x) * 4 + 通道。返回 1 = 读到。 */
static int
d12p_sm67_rt_read(const D12P_SM67_RT *t, UINT32 *dst)
{
   D3D12_RANGE all, none;
   void *p = NULL;
   HRESULT hr;

   all.Begin = 0;
   all.End = (SIZE_T)t->total;
   none.Begin = 0;
   none.End = 0;
   hr = t->rb->lpVtbl->Map(t->rb, 0, &all, &p);
   if (FAILED(hr) || p == NULL)
      return 0;
   for (unsigned y = 0; y < D12P_SM67_RT_SIZE; y++) {
      const UINT32 *row = (const UINT32 *)((const unsigned char *)p + (size_t)y * t->fp.Footprint.RowPitch);

      for (unsigned x = 0; x < D12P_SM67_RT_SIZE; x++)
         for (unsigned c = 0; c < 4u; c++)
            dst[(y * D12P_SM67_RT_SIZE + x) * 4u + c] = row[x * 4u + c];
   }
   t->rb->lpVtbl->Unmap(t->rb, 0, NULL);
   return 1;
}

/*
 * 把整张 4x4 的四个 8 位通道拷进 dst：下标与 d12p_sm67_rt_read 相同，每个通道是
 * 0～255 的 UNORM 原值。sm61_attr_at_vertex 的差值一项用 R8G8B8A8_UNORM 目标，
 * 差值乘 20 写进 8 位后为 0 即差小于 1/(2*255*20)。
 */
static int
d12p_sm67_rt_read_unorm8(const D12P_SM67_RT *t, UINT32 *dst)
{
   D3D12_RANGE all, none;
   void *p = NULL;
   HRESULT hr;

   all.Begin = 0;
   all.End = (SIZE_T)t->total;
   none.Begin = 0;
   none.End = 0;
   hr = t->rb->lpVtbl->Map(t->rb, 0, &all, &p);
   if (FAILED(hr) || p == NULL)
      return 0;
   for (unsigned y = 0; y < D12P_SM67_RT_SIZE; y++) {
      const unsigned char *row =
          (const unsigned char *)p + (size_t)y * t->fp.Footprint.RowPitch;

      for (unsigned x = 0; x < D12P_SM67_RT_SIZE; x++)
         for (unsigned c = 0; c < 4u; c++)
            dst[(y * D12P_SM67_RT_SIZE + x) * 4u + c] = row[x * 4u + c];
   }
   t->rb->lpVtbl->Unmap(t->rb, 0, NULL);
   return 1;
}

/*
 * sm67_quad_vote：cs_6_7、64 个线程。condA = (gi % 5 == 0)、condB = (gi < 32)，
 * 每线程写四个双字的 QuadAny 与 QuadAll。按线程下标拼成 64 位掩码比对：condA 的
 * QuadAny 是 0xf0ffff0ffff0ffff、QuadAll 全 0；condB 两项都是 0x00000000ffffffff。
 */
static void
d12p_sm67_quad_vote(unsigned idx, ID3D12Device *dev)
{
   char why[192] = "";

   if (!d12p_sm6_begin(dev, "sm67_quad_vote", D12P_SM67_MIN, NULL))
      return;
   d12p_test("sm67_quad_vote",
             d12p_sm6_dispatch(idx, dev, "sm67_quad_vote", "sm67_quad_vote", NULL, 0u,
                               (UINT64)D12P_SM6_THREADS * 16u, NULL, d12p_sm6_check_quad_vote, why, sizeof(why)),
             why);
}

/* sm67_cmp_level 的图样：4x4、三级 R32_FLOAT，第 i 级全填 (i + 1) * 0.25 */
static UINT32
d12p_sm6_want_cmp_level(unsigned mip, unsigned x, unsigned y)
{
   (void)x;
   (void)y;
   return d12p_sm6_f32_bits((float)(mip + 1u) * 0.25f);
}

/*
 * sm67_cmp_level：4x4、三级 R32_FLOAT 的比较采样。比较采样器点过滤、LESS、参考值 0.6，
 * 三个 LOD 各取一次：第 0、1 级的纹素是 0.25 与 0.5，都小于参考值；第 2 级是 0.75，
 * 比较通过。写回三个浮点，期望 0 0 1。
 */
static void
d12p_sm67_cmp_level(unsigned idx, ID3D12Device *dev)
{
   static const char *const test = "sm67_cmp_level";
   static const UINT32 consts[4] = { 0u, 0u, 0u, 0u };
   static const float want[3] = { 0.0f, 0.0f, 1.0f };
   D3D12_RESOURCE_DESC desc;
   D3D12_SAMPLER_DESC sd;
   ID3D12Resource *tex = NULL;
   D12P_SM6_TEX t;
   const char *stage = "begin";
   UINT32 words[4] = { 0u, 0u, 0u, 0u };
   char why[192] = "";
   HRESULT hr;
   int ok = 1;

   if (!d12p_sm6_begin(dev, test, D12P_SM67_MIN, "AdvancedTextureOpsSupported"))
      return;
   if (!d12p_sm6_level_begin(dev, test))
      return;
   hr = d12p_sm6_tex_begin(dev, test, 3ull * 4u, &t, &stage);
   if (SUCCEEDED(hr)) {
      d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, 4, 4, 1, 3, DXGI_FORMAT_R32_FLOAT, 1,
                            D3D12_RESOURCE_FLAG_NONE);
      stage = "texture";
      hr = d12p_sm6_tex_upload(dev, t.pass.list, &desc, d12p_sm6_want_cmp_level, &tex, &t.upload);
   }
   if (SUCCEEDED(hr)) {
      d12p_sm6_srv_tex2d(dev, tex, DXGI_FORMAT_R32_FLOAT, 3, d12p_bind_slot(t.cpu, 0u, t.inc));
      memset(&sd, 0, sizeof(sd));
      sd.Filter = D3D12_FILTER_COMPARISON_MIN_MAG_MIP_POINT;
      sd.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
      sd.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
      sd.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
      sd.MipLODBias = 0.0f;
      sd.MaxAnisotropy = 1;
      sd.ComparisonFunc = D3D12_COMPARISON_FUNC_LESS;
      sd.MinLOD = 0.0f;
      sd.MaxLOD = D3D12_FLOAT32_MAX;
      dev->lpVtbl->CreateSampler(dev, &sd, d12p_bind_slot(t.shcpu, 0u, t.sinc));
      d12p_sm6_tex_bind(t.pass.list, &t, consts);
      d12p_compute_transition(t.pass.list, t.out, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
      t.pass.list->lpVtbl->Dispatch(t.pass.list, 1, 1, 1);
      stage = "run";
      if (!d12p_sm6_tex_finish(idx, test, dev, &t, words, 4u, why, sizeof(why))) {
         ok = 0;
      }
   } else {
      ok = 0;
      snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)hr);
   }
   if (ok) {
      for (unsigned i = 0; i < 3u; i++) {
         if (d12p_sm6_f32(words[i]) != want[i]) {
            ok = 0;
            snprintf(why, sizeof(why), "index=%u got=%g want=%g", i, (double)d12p_sm6_f32(words[i]), (double)want[i]);
            break;
         }
      }
   }
   printf("D12P-SM6 a%u test=%s got=%g,%g,%g want=%g,%g,%g\n", idx, test, (double)d12p_sm6_f32(words[0]),
          (double)d12p_sm6_f32(words[1]), (double)d12p_sm6_f32(words[2]), (double)want[0], (double)want[1],
          (double)want[2]);
   d12p_test(test, ok, ok ? "" : why);
   d12p_sm6_tex_end(&t);
   if (tex != NULL)
      tex->lpVtbl->Release(tex);
}

/* sm67_raw_gather 的图样：4x4 R32_UINT，纹素是 0x200 + y * 4 + x */
static UINT32
d12p_sm6_want_raw_gather_fill(unsigned mip, unsigned x, unsigned y)
{
   (void)mip;
   return 0x200u + y * 4u + x;
}

/*
 * sm67_raw_gather：GatherRaw 取 uv (0.5, 0.5) 处 2x2 的四个纹素，点采样把 uv 落到
 * 纹素 (1, 1) 起的方框。次序是左下、右下、右上、左上，即 (1,2)、(2,2)、(2,1)、(1,1)。
 */
static void
d12p_sm67_raw_gather(unsigned idx, ID3D12Device *dev)
{
   static const char *const test = "sm67_raw_gather";
   static const UINT32 consts[4] = { 0u, 0u, 0u, 0u };
   D3D12_RESOURCE_DESC desc;
   ID3D12Resource *tex = NULL;
   D12P_SM6_TEX t;
   const char *stage = "begin";
   UINT32 words[4] = { 0u, 0u, 0u, 0u };
   char why[192] = "";
   HRESULT hr;
   int ok = 1;

   if (!d12p_sm6_begin(dev, test, D12P_SM67_MIN, "AdvancedTextureOpsSupported"))
      return;
   if (!d12p_sm6_level_begin(dev, test))
      return;
   hr = d12p_sm6_tex_begin(dev, test, 4ull * 4u, &t, &stage);
   if (SUCCEEDED(hr)) {
      d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, 4, 4, 1, 1, DXGI_FORMAT_R32_UINT, 1,
                            D3D12_RESOURCE_FLAG_NONE);
      stage = "texture";
      hr = d12p_sm6_tex_upload(dev, t.pass.list, &desc, d12p_sm6_want_raw_gather_fill, &tex, &t.upload);
   }
   if (SUCCEEDED(hr)) {
      d12p_sm6_srv_tex2d(dev, tex, DXGI_FORMAT_R32_UINT, 1, d12p_bind_slot(t.cpu, 0u, t.inc));
      d12p_sm6_tex_bind(t.pass.list, &t, consts);
      d12p_compute_transition(t.pass.list, t.out, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
      t.pass.list->lpVtbl->Dispatch(t.pass.list, 1, 1, 1);
      if (!d12p_sm6_tex_finish(idx, test, dev, &t, words, 4u, why, sizeof(why)))
         ok = 0;
   } else {
      ok = 0;
      snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)hr);
   }
   if (ok) {
      for (unsigned i = 0; i < 4u; i++) {
         if (words[i] != d12p_sm6_want_raw_gather(i)) {
            ok = 0;
            snprintf(why, sizeof(why), "index=%u got=0x%08lx want=0x%08lx", i, (unsigned long)words[i],
                     (unsigned long)d12p_sm6_want_raw_gather(i));
            break;
         }
      }
   }
   printf("D12P-SM6 a%u test=%s got=0x%08lx,0x%08lx,0x%08lx,0x%08lx\n", idx, test, (unsigned long)words[0],
          (unsigned long)words[1], (unsigned long)words[2], (unsigned long)words[3]);
   d12p_test(test, ok, ok ? "" : why);
   d12p_sm6_tex_end(&t);
   if (tex != NULL)
      tex->lpVtbl->Release(tex);
}

/* sm67_prog_offset 的六组偏移；纹理 16x16，纹素 0x1000 + y * 16 + x */
static const int d12p_sm6_prog_offsets[6][2] = {
   { 0, 0 }, { 1, -1 }, { 7, 7 }, { -8, -8 }, { 9, -9 }, { 15, 16 },
};

static UINT32
d12p_sm6_want_prog_offset_fill(unsigned mip, unsigned x, unsigned y)
{
   (void)mip;
   return 0x1000u + y * 16u + x;
}

/* 偏移按 4 位有符号数取低位：低 4 位 0～7 是 0～7，8～15 是 -8～-1；坐标按 16 回绕 */
static UINT32
d12p_sm6_want_prog_offset(unsigned round)
{
   unsigned bits, x, y;
   int dx, dy;

   if (round >= 6u)
      return 0u;
   bits = (unsigned)d12p_sm6_prog_offsets[round][0] & 0xfu;
   dx = bits >= 8u ? (int)bits - 16 : (int)bits;
   bits = (unsigned)d12p_sm6_prog_offsets[round][1] & 0xfu;
   dy = bits >= 8u ? (int)bits - 16 : (int)bits;
   x = (8u + (unsigned)dx) & 0xfu;
   y = (8u + (unsigned)dy) & 0xfu;
   return 0x1000u + y * 16u + x;
}

/*
 * sm67_prog_offset：16x16、R32_UINT 的纹理上用变量偏移 Load (8, 8)。六组偏移录在
 * 同一条命令列表里，每轮换一次根常量（偏移与这一轮的输出下标）：偏移只取低 4 位，
 * 9 与 -9 分别是 -7 与 7，15 与 16 分别是 -1 与 0。
 */
static void
d12p_sm67_prog_offset(unsigned idx, ID3D12Device *dev)
{
   static const char *const test = "sm67_prog_offset";
   D3D12_RESOURCE_DESC desc;
   ID3D12Resource *tex = NULL;
   D12P_SM6_TEX t;
   const char *stage = "begin";
   UINT32 words[8] = { 0u };
   char why[192] = "";
   HRESULT hr;
   int ok = 1;

   if (!d12p_sm6_begin(dev, test, D12P_SM67_MIN, "AdvancedTextureOpsSupported"))
      return;
   if (!d12p_sm6_level_begin(dev, test))
      return;
   hr = d12p_sm6_tex_begin(dev, test, 6ull * 4u, &t, &stage);
   if (SUCCEEDED(hr)) {
      d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, 16, 16, 1, 1, DXGI_FORMAT_R32_UINT, 1,
                            D3D12_RESOURCE_FLAG_NONE);
      stage = "texture";
      hr = d12p_sm6_tex_upload(dev, t.pass.list, &desc, d12p_sm6_want_prog_offset_fill, &tex, &t.upload);
   }
   if (SUCCEEDED(hr)) {
      ID3D12GraphicsCommandList *cl = t.pass.list;

      d12p_sm6_srv_tex2d(dev, tex, DXGI_FORMAT_R32_UINT, 1, d12p_bind_slot(t.cpu, 0u, t.inc));
      d12p_compute_transition(cl, t.out, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
      for (unsigned r = 0; r < 6u; r++) {
         UINT32 consts[4];

         consts[0] = (UINT32)d12p_sm6_prog_offsets[r][0];
         consts[1] = (UINT32)d12p_sm6_prog_offsets[r][1];
         consts[2] = r;
         consts[3] = 0u;
         d12p_sm6_tex_bind(cl, &t, consts);
         cl->lpVtbl->Dispatch(cl, 1, 1, 1);
      }
      stage = "run";
      if (!d12p_sm6_tex_finish(idx, test, dev, &t, words, 8u, why, sizeof(why)))
         ok = 0;
   } else {
      ok = 0;
      snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)hr);
   }
   if (ok) {
      for (unsigned r = 0; r < 6u; r++) {
         if (words[r] != d12p_sm6_want_prog_offset(r)) {
            ok = 0;
            snprintf(why, sizeof(why), "index=%u off=(%d,%d) got=0x%08lx want=0x%08lx", r,
                     d12p_sm6_prog_offsets[r][0], d12p_sm6_prog_offsets[r][1], (unsigned long)words[r],
                     (unsigned long)d12p_sm6_want_prog_offset(r));
            break;
         }
      }
   }
   printf("D12P-SM6 a%u test=%s got=", idx, test);
   for (unsigned r = 0; r < 6u; r++)
      printf("%s0x%08lx", r == 0u ? "" : ",", (unsigned long)words[r]);
   printf(" want=");
   for (unsigned r = 0; r < 6u; r++)
      printf("%s0x%08lx", r == 0u ? "" : ",", (unsigned long)d12p_sm6_want_prog_offset(r));
   printf("\n");
   d12p_test(test, ok, ok ? "" : why);
   d12p_sm6_tex_end(&t);
   if (tex != NULL)
      tex->lpVtbl->Release(tex);
}

/* sm67_int_sample 的三轮 uv；出界的一轮取整数边框色 0xdead */
static const float d12p_sm6_int_uv[3][2] = { { 0.125f, 0.125f }, { 0.875f, 0.375f }, { 1.5f, 0.5f } };

static UINT32
d12p_sm6_want_int_sample_fill(unsigned mip, unsigned x, unsigned y)
{
   (void)mip;
   return 0x100u + y * 4u + x;
}

static UINT32
d12p_sm6_want_int_sample(unsigned round)
{
   if (round == 0u)
      return 0x100u;
   if (round == 1u)
      return 0x107u;
   return 0xdeadu;
}

/*
 * sm67_int_sample：4x4、R32_UINT 的纹理用整数采样器 SampleLevel 取 .r。采样器点过滤、
 * 寻址 BORDER、整数边框色 (0xdead, 0xbeef, 0xcafe, 0xf00d)。三次取样的 uv 是
 * (0.125, 0.125)、(0.875, 0.375)、(1.5, 0.5)：前两次落在纹素 (0, 0) 与 (3, 1)，
 * 最后一次的 u 出界取边框色。
 */
static void
d12p_sm67_int_sample(unsigned idx, ID3D12Device *dev)
{
   static const char *const test = "sm67_int_sample";
   D3D12_RESOURCE_DESC desc;
   ID3D12Resource *tex = NULL;
   D12P_SM6_TEX t;
   const char *stage = "begin";
   UINT32 words[4] = { 0u, 0u, 0u, 0u };
   char why[192] = "";
   HRESULT hr;
   int ok = 1;

   if (!d12p_sm6_begin(dev, test, D12P_SM67_MIN, "AdvancedTextureOpsSupported"))
      return;
   if (!d12p_sm6_level_begin(dev, test))
      return;
   hr = d12p_sm6_tex_begin(dev, test, 3ull * 4u, &t, &stage);
   if (SUCCEEDED(hr)) {
      d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, 4, 4, 1, 1, DXGI_FORMAT_R32_UINT, 1,
                            D3D12_RESOURCE_FLAG_NONE);
      stage = "texture";
      hr = d12p_sm6_tex_upload(dev, t.pass.list, &desc, d12p_sm6_want_int_sample_fill, &tex, &t.upload);
   }
   if (SUCCEEDED(hr)) {
      d12p_sm6_srv_tex2d(dev, tex, DXGI_FORMAT_R32_UINT, 1, d12p_bind_slot(t.cpu, 0u, t.inc));
      stage = "sampler";
      hr = d12p_sm6_uint_border_sampler(dev, &t);
   }
   if (SUCCEEDED(hr)) {
      ID3D12GraphicsCommandList *cl = t.pass.list;

      d12p_compute_transition(cl, t.out, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
      for (unsigned r = 0; r < 3u; r++) {
         UINT32 consts[4];

         memcpy(&consts[0], &d12p_sm6_int_uv[r][0], 4u);
         memcpy(&consts[1], &d12p_sm6_int_uv[r][1], 4u);
         consts[2] = r;
         consts[3] = 0u;
         d12p_sm6_tex_bind(cl, &t, consts);
         cl->lpVtbl->Dispatch(cl, 1, 1, 1);
      }
      stage = "run";
      if (!d12p_sm6_tex_finish(idx, test, dev, &t, words, 4u, why, sizeof(why)))
         ok = 0;
   } else {
      ok = 0;
      snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)hr);
   }
   if (ok) {
      for (unsigned r = 0; r < 3u; r++) {
         if (words[r] != d12p_sm6_want_int_sample(r)) {
            ok = 0;
            snprintf(why, sizeof(why), "index=%u uv=(%g,%g) got=0x%08lx want=0x%08lx", r,
                     (double)d12p_sm6_int_uv[r][0], (double)d12p_sm6_int_uv[r][1], (unsigned long)words[r],
                     (unsigned long)d12p_sm6_want_int_sample(r));
            break;
         }
      }
   }
   printf("D12P-SM6 a%u test=%s got=0x%08lx,0x%08lx,0x%08lx want=0x%08lx,0x%08lx,0x%08lx\n", idx, test,
          (unsigned long)words[0], (unsigned long)words[1], (unsigned long)words[2],
          (unsigned long)d12p_sm6_want_int_sample(0u), (unsigned long)d12p_sm6_want_int_sample(1u),
          (unsigned long)d12p_sm6_want_int_sample(2u));
   d12p_test(test, ok, ok ? "" : why);
   d12p_sm6_tex_end(&t);
   if (tex != NULL)
      tex->lpVtbl->Release(tex);
}

/* sm67_msaa_uav 的期望：((y * 8 + x) << 4) | s；像素 (0, 0) 的采样 0 另加 0x10000 */
static UINT32
d12p_sm6_want_msaa(UINT64 i)
{
   const unsigned pixel = (unsigned)(i / D12P_SM67_MSAA_SAMPLES);
   const unsigned sample = (unsigned)(i % D12P_SM67_MSAA_SAMPLES);
   const unsigned x = pixel % D12P_SM67_MSAA_SIZE;
   const unsigned y = pixel / D12P_SM67_MSAA_SIZE;

   if (x == 0u && y == 0u && sample == 0u)
      return 0x10000u;
   return ((y * D12P_SM67_MSAA_SIZE + x) << 4u) | sample;
}

/*
 * sm67_msaa_uav：4 倍、8x8、R32_UINT 的纹理上先写全部采样（每像素四个，
 * (y * 8 + x) << 4 | s），再对像素 (0, 0) 的采样 0 做整数原子加 0x10000；第二个计算
 * 着色器用 Texture2DMS 的 Load 把 256 个采样读进输出缓冲。逐采样比，并打总和。
 */
static void
d12p_sm67_msaa_uav(unsigned idx, ID3D12Device *dev)
{
   static const char *const test = "sm67_msaa_uav";
   static const UINT32 consts[4] = { 0u, 0u, 0u, 0u };
   D3D12_RESOURCE_DESC desc;
   const struct d12p_pso_dxil *read_sh = d12p_sm6_find("sm67_msaa_uav_read");
   ID3D12Resource *tex = NULL;
   D12P_SM6_TEX t;
   ID3D12PipelineState *read_pso = NULL;
   const char *stage = "begin";
   UINT32 words[D12P_SM67_MSAA_WORDS];
   UINT64 sum = 0ull;
   char why[192] = "";
   HRESULT hr;
   int ok = 1;

   memset(words, 0, sizeof(words));
   if (!d12p_sm6_begin(dev, test, D12P_SM67_MIN, "WriteableMSAATexturesSupported"))
      return;
   if (!d12p_sm6_level_begin(dev, test))
      return;
   hr = d12p_sm6_tex_begin(dev, "sm67_msaa_uav_write", (UINT64)D12P_SM67_MSAA_WORDS * 4u, &t, &stage);
   if (SUCCEEDED(hr)) {
      stage = "texture";
      /*
       * 多重采样资源必须带 ALLOW_RENDER_TARGET 或 ALLOW_DEPTH_STENCIL 才建得出（D3D12
       * 的建资源规则），可写的多重采样纹理因此同时带 ALLOW_UNORDERED_ACCESS 与
       * ALLOW_RENDER_TARGET；带 ALLOW_DEPTH_STENCIL 的不能建 UAV 视图，规范也不许两者
       * 同时出现（Writable MSAA Textures 一节）。
       */
      d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, D12P_SM67_MSAA_SIZE, D12P_SM67_MSAA_SIZE,
                            1, 1, DXGI_FORMAT_R32_UINT, D12P_SM67_MSAA_SAMPLES,
                            D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS | D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
      hr = d12p_tex_committed(dev, &desc, &tex);
      if (SUCCEEDED(hr) && tex == NULL)
         hr = E_FAIL;
   }
   if (SUCCEEDED(hr)) {
      stage = "read_pso";
      if (!d12p_pso_container_ok(read_sh))
         hr = E_FAIL;
      else
         hr = d12p_pso_open_cs(dev, t.rs, read_sh, &read_pso);
      if (SUCCEEDED(hr) && read_pso == NULL)
         hr = E_FAIL;
   }
   if (SUCCEEDED(hr)) {
      ID3D12GraphicsCommandList *cl = t.pass.list;
      D3D12_RESOURCE_BARRIER uav_barrier;

      /*
       * 根签名 1.1 的 SRV 范围缺省是 DATA_STATIC_WHILE_SET_AT_EXECUTE：从设表起资源就
       * 必须处于可读状态。写的一遍纹理处于 UNORDERED_ACCESS，t0 因此先指空视图（槽 0），
       * 纹理的 SRV 放在槽 3，转成 NON_PIXEL_SHADER_RESOURCE 之后才把 t0 一张表改指过去。
       */
      d12p_sm6_uav_tex2dms(dev, tex, DXGI_FORMAT_R32_UINT, d12p_bind_slot(t.cpu, 2u, t.inc));
      d12p_sm6_srv_tex2dms(dev, NULL, DXGI_FORMAT_R32_UINT, d12p_bind_slot(t.cpu, 0u, t.inc));
      d12p_sm6_srv_tex2dms(dev, tex, DXGI_FORMAT_R32_UINT, d12p_bind_slot(t.cpu, 3u, t.inc));
      d12p_compute_transition(cl, tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
      d12p_compute_transition(cl, t.out, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
      d12p_sm6_tex_bind(cl, &t, consts);
      cl->lpVtbl->Dispatch(cl, 1, 1, 1);
      memset(&uav_barrier, 0, sizeof(uav_barrier));
      uav_barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
      uav_barrier.UAV.pResource = tex;
      cl->lpVtbl->ResourceBarrier(cl, 1, &uav_barrier);
      d12p_compute_transition(cl, tex, D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                              D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
      cl->lpVtbl->SetPipelineState(cl, read_pso);
      cl->lpVtbl->SetComputeRootDescriptorTable(cl, 0, d12p_compute_gpu_slot(t.gpu, 3u, t.inc));
      cl->lpVtbl->Dispatch(cl, 1, 1, 1);
      stage = "run";
      if (!d12p_sm6_tex_finish(idx, test, dev, &t, words, D12P_SM67_MSAA_WORDS, why, sizeof(why)))
         ok = 0;
   } else {
      ok = 0;
      snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)hr);
   }
   for (unsigned i = 0; i < D12P_SM67_MSAA_WORDS; i++)
      sum += words[i];
   if (ok) {
      for (unsigned i = 0; i < D12P_SM67_MSAA_WORDS; i++) {
         if (words[i] != d12p_sm6_want_msaa(i)) {
            ok = 0;
            snprintf(why, sizeof(why), "index=%u pixel=(%u,%u) sample=%u got=0x%08lx want=0x%08lx", i,
                     (i / D12P_SM67_MSAA_SAMPLES) % D12P_SM67_MSAA_SIZE,
                     (i / D12P_SM67_MSAA_SAMPLES) / D12P_SM67_MSAA_SIZE, i % D12P_SM67_MSAA_SAMPLES,
                     (unsigned long)words[i], (unsigned long)d12p_sm6_want_msaa(i));
            break;
         }
      }
   }
   printf("D12P-SM6 a%u test=%s pixel00=0x%08lx,0x%08lx,0x%08lx,0x%08lx pixel77=0x%08lx sum=%llu\n", idx, test,
          (unsigned long)words[0], (unsigned long)words[1], (unsigned long)words[2], (unsigned long)words[3],
          (unsigned long)words[(63u * 4u) + 3u], (unsigned long long)sum);
   d12p_test(test, ok, ok ? "" : why);
   if (read_pso != NULL)
      read_pso->lpVtbl->Release(read_pso);
   d12p_sm6_tex_end(&t);
   if (tex != NULL)
      tex->lpVtbl->Release(tex);
}

/* sm68_cmp 的图样：64x64、七级 R32_FLOAT，第 i 级全填 (i + 1) * 0.1 */
static UINT32
d12p_sm6_want_sm68_cmp_fill(unsigned mip, unsigned x, unsigned y)
{
   (void)x;
   (void)y;
   return d12p_sm6_f32_bits((float)(mip + 1u) * 0.1f);
}

/*
 * sm68_cmp：64x64、七级的比较采样，比较函数 LESS、参考值 0.25。64 个线程各写四个：
 * SampleCmpGrad 的梯度 4/64 得到 LOD 2（第 2 级是 0.3，比较通过）、1/64 得到 LOD 0
 * （第 0 级是 0.1，不通过）；SampleCmpBias 的偏置 2 得到第 2 级、偏置 0 得到第 0 级。
 * 期望依次是 1、0、1、0。
 */
static void
d12p_sm68_cmp(unsigned idx, ID3D12Device *dev)
{
   static const char *const test = "sm68_cmp";
   static const UINT32 consts[4] = { 0u, 0u, 0u, 0u };
   static const float window[4] = { 1.0f, 0.0f, 1.0f, 0.0f };
   D3D12_RESOURCE_DESC desc;
   D3D12_SAMPLER_DESC sd;
   ID3D12Resource *tex = NULL;
   D12P_SM6_TEX t;
   const char *stage = "begin";
   UINT32 words[D12P_SM68_CMP_OUT];
   char why[192] = "";
   HRESULT hr;
   int ok = 1;

   memset(words, 0, sizeof(words));
   if (!d12p_sm6_begin(dev, test, D12P_SM68_MIN, "SampleCmpGradientAndBiasSupported"))
      return;
   if (!d12p_sm6_level_begin(dev, test))
      return;
   hr = d12p_sm6_tex_begin(dev, test, (UINT64)D12P_SM68_CMP_OUT * 4u, &t, &stage);
   if (SUCCEEDED(hr)) {
      d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, D12P_SM68_CMP_SIZE, D12P_SM68_CMP_SIZE, 1,
                            D12P_SM68_CMP_MIPS, DXGI_FORMAT_R32_FLOAT, 1, D3D12_RESOURCE_FLAG_NONE);
      stage = "texture";
      hr = d12p_sm6_tex_upload(dev, t.pass.list, &desc, d12p_sm6_want_sm68_cmp_fill, &tex, &t.upload);
   }
   if (SUCCEEDED(hr)) {
      ID3D12GraphicsCommandList *cl = t.pass.list;

      d12p_sm6_srv_tex2d(dev, tex, DXGI_FORMAT_R32_FLOAT, D12P_SM68_CMP_MIPS, d12p_bind_slot(t.cpu, 0u, t.inc));
      memset(&sd, 0, sizeof(sd));
      sd.Filter = D3D12_FILTER_COMPARISON_MIN_MAG_MIP_POINT;
      sd.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
      sd.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
      sd.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
      sd.MipLODBias = 0.0f;
      sd.MaxAnisotropy = 1;
      sd.ComparisonFunc = D3D12_COMPARISON_FUNC_LESS;
      sd.MinLOD = 0.0f;
      sd.MaxLOD = D3D12_FLOAT32_MAX;
      dev->lpVtbl->CreateSampler(dev, &sd, d12p_bind_slot(t.shcpu, 0u, t.sinc));
      d12p_sm6_tex_bind(cl, &t, consts);
      d12p_compute_transition(cl, t.out, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
      cl->lpVtbl->Dispatch(cl, 1, 1, 1);
      stage = "run";
      if (!d12p_sm6_tex_finish(idx, test, dev, &t, words, D12P_SM68_CMP_OUT, why, sizeof(why)))
         ok = 0;
   } else {
      ok = 0;
      snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)hr);
   }
   if (ok) {
      for (unsigned th = 0; th < D12P_SM6_THREADS && ok; th++) {
         for (unsigned c = 0; c < 4u; c++) {
            if (d12p_sm6_f32(words[th * 4u + c]) != window[c]) {
               ok = 0;
               snprintf(why, sizeof(why), "thread=%u field=%s got=%g want=%g", th,
                        c == 0u ? "cmp_grad_4" : (c == 1u ? "cmp_grad_1" : (c == 2u ? "cmp_bias_2" : "cmp_bias_0")),
                        (double)d12p_sm6_f32(words[th * 4u + c]), (double)window[c]);
               break;
            }
         }
      }
   }
   printf("D12P-SM6 a%u test=%s thread0=%g,%g,%g,%g want=%g,%g,%g,%g\n", idx, test,
          (double)d12p_sm6_f32(words[0]), (double)d12p_sm6_f32(words[1]), (double)d12p_sm6_f32(words[2]),
          (double)d12p_sm6_f32(words[3]), (double)window[0], (double)window[1], (double)window[2],
          (double)window[3]);
   d12p_test(test, ok, ok ? "" : why);
   d12p_sm6_tex_end(&t);
   if (tex != NULL)
      tex->lpVtbl->Release(tex);
}

/*
 * sm67_helper_ps：4x4、R32G32B32A32_UINT 的离屏目标上画点列表的一个点，顶点在
 * NDC (-0.75, 0.75)，只覆盖像素 (0, 0)。两份像素着色器一份带
 * [WaveOpsIncludeHelperLanes]、一份不带：带属性时波里的线程数含三个辅助线程
 * （4 与 3），不带时只算活动线程（1 与 0）；QuadAny 与 QuadAll 恒看四元组全部四路，
 * 两份的第三、四项都是 1 与 0。其余 15 个像素保持清除值 0。
 */
static void
d12p_sm67_helper_ps(unsigned idx, ID3D12Device *dev)
{
   static const char *const test = "sm67_helper_ps";
   static const UINT32 want[2][4] = { { 4u, 3u, 1u, 0u }, { 1u, 0u, 1u, 0u } };
   static const char *const names[2] = { "sm67_helper_ps", "sm67_helper_ps_nohint" };
   const struct d12p_pso_dxil *vs = d12p_sm6_find("sm67_helper_vs");
   DXGI_FORMAT fmt = DXGI_FORMAT_R32G32B32A32_UINT;
   D12P_DRAW_PASS pass;
   D12P_SM67_RT rt[2];
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso[2] = { NULL, NULL };
   UINT32 pix[2][D12P_SM67_RT_SIZE * D12P_SM67_RT_SIZE * 4u];
   const char *stage = "rs";
   char why[192] = "";
   HRESULT rs_hr = E_FAIL, pass_hr = E_FAIL, target_hr[2] = { E_FAIL, E_FAIL }, pso_hr[2] = { E_FAIL, E_FAIL };
   int ok = 1;

   memset(rt, 0, sizeof(rt));
   memset(pix, 0, sizeof(pix));
   memset(&pass, 0, sizeof(pass));
   if (!d12p_sm6_begin(dev, test, D12P_SM67_MIN, NULL))
      return;
   if (!d12p_sm6_level_begin(dev, test))
      return;
   pass_hr = d12p_draw_pass_create(dev, &pass);
   for (unsigned r = 0; r < 2u; r++) {
      stage = "target";
      if (SUCCEEDED(pass_hr))
         target_hr[r] = d12p_sm67_rt_create(dev, fmt, &rt[r], &stage);
   }
   if (SUCCEEDED(pass_hr))
      d12p_gfx_fill_ia_rs(&ver);
   if (SUCCEEDED(pass_hr))
      rs_hr = d12p_gfx_rs_line("D12P-SM6", idx, test, "rs", dev, &ver, &rs, why, sizeof(why));
   if (SUCCEEDED(rs_hr)) {
      for (unsigned r = 0; r < 2u; r++) {
         const struct d12p_pso_dxil *ps = d12p_sm6_find(names[r]);

         pso_hr[r] = d12p_sm67_gfx_pso(dev, rs, vs, ps, D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT, fmt, &pso[r]);
         printf("D12P-SM6 a%u test=%s item=%s stage=pso hr=0x%08lx\n", idx, test, names[r], (unsigned long)pso_hr[r]);
      }
   }
   if (FAILED(pass_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=pass hr=0x%08lx", (unsigned long)pass_hr);
   } else if (FAILED(target_hr[0]) || FAILED(target_hr[1])) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=target hr=0x%08lx,0x%08lx", (unsigned long)target_hr[0],
               (unsigned long)target_hr[1]);
   } else if (FAILED(rs_hr)) {
      ok = 0;
   } else if (FAILED(pso_hr[0]) || FAILED(pso_hr[1])) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=pso hr=0x%08lx,0x%08lx", (unsigned long)pso_hr[0],
               (unsigned long)pso_hr[1]);
   }

   if (ok) {
      ID3D12GraphicsCommandList *cl = pass.list;

      for (unsigned r = 0; r < 2u; r++) {
         d12p_sm67_rt_begin(cl, &rt[r]);
         cl->lpVtbl->SetGraphicsRootSignature(cl, rs);
         cl->lpVtbl->SetPipelineState(cl, pso[r]);
         cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_POINTLIST);
         cl->lpVtbl->DrawInstanced(cl, 1, 1, 0, 0);
         d12p_sm67_rt_copy(cl, &rt[r]);
      }
      {
         D12P_CMD_RUN exec;
         HRESULT close_hr = cl->lpVtbl->Close(cl);

         memset(&exec, 0, sizeof(exec));
         d12p_cmd_execute_wait(dev, pass.queue, cl, &exec);
         printf("D12P-SM6 a%u test=%s stage=run close_hr=0x%08lx fence_hr=0x%08lx wait=%lu\n", idx, test,
                (unsigned long)close_hr, (unsigned long)exec.fence_hr, (unsigned long)exec.wait);
         if (FAILED(close_hr) || exec.wait != WAIT_OBJECT_0) {
            ok = 0;
            snprintf(why, sizeof(why), "stage=run close_hr=0x%08lx wait=%lu", (unsigned long)close_hr,
                     (unsigned long)exec.wait);
         }
      }
   }
   if (ok) {
      for (unsigned r = 0; r < 2u; r++) {
         if (!d12p_sm67_rt_read(&rt[r], pix[r])) {
            ok = 0;
            snprintf(why, sizeof(why), "stage=read item=%s", names[r]);
            break;
         }
      }
   }
   if (ok) {
      for (unsigned y = 0; y < D12P_SM67_RT_SIZE; y++) {
         for (unsigned x = 0; x < D12P_SM67_RT_SIZE; x++) {
            for (unsigned r = 0; r < 2u; r++) {
               const UINT32 *px = &pix[r][(y * D12P_SM67_RT_SIZE + x) * 4u];
               const int first = x == 0u && y == 0u;

               for (unsigned c = 0; c < 4u; c++) {
                  const UINT32 exp = first ? want[r][c] : 0u;

                  if (px[c] != exp && ok) {
                     ok = 0;
                     snprintf(why, sizeof(why), "item=%s pixel=(%u,%u) field=%s got=%lu want=%lu", names[r], x, y,
                              c == 0u ? "count" : (c == 1u ? "helper" : (c == 2u ? "any_helper" : "all_active")),
                              (unsigned long)px[c], (unsigned long)exp);
                  }
               }
            }
         }
      }
   }
   if (pix[0][0] || pix[0][1] || pix[0][2] || pix[0][3] || pix[1][0] || pix[1][1] || pix[1][2] || pix[1][3])
      printf("D12P-SM6 a%u test=%s hint=(%lu,%lu,%lu,%lu) nohint=(%lu,%lu,%lu,%lu)\n", idx, test,
             (unsigned long)pix[0][0], (unsigned long)pix[0][1], (unsigned long)pix[0][2],
             (unsigned long)pix[0][3], (unsigned long)pix[1][0], (unsigned long)pix[1][1],
             (unsigned long)pix[1][2], (unsigned long)pix[1][3]);
   d12p_test(test, ok, ok ? "" : why);
   for (unsigned r = 0; r < 2u; r++) {
      if (pso[r] != NULL)
         pso[r]->lpVtbl->Release(pso[r]);
      d12p_sm67_rt_destroy(&rt[r]);
   }
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   d12p_draw_pass_destroy(&pass);
}

/*
 * sm68_start_vertex：vs_6_8 输出 SV_StartVertexLocation 与 SV_StartInstanceLocation，
 * 画满屏三角形，读像素 (1, 1)。第一次 DrawInstanced(3, 1, 5, 7) 得 (5, 7)；第二次
 * DrawIndexedInstanced(3, 1, 0, -2, 3) 的索引用 2、3、4，BaseVertexLocation 是 -2，
 * 得 (0xfffffffe, 3)。两次画进两张 4x4、R32G32_UINT 的离屏目标，各拷进自己的回读缓冲。
 */
static void
d12p_sm68_start_vertex(unsigned idx, ID3D12Device *dev)
{
   static const char *const test = "sm68_start_vertex";
   static const UINT32 want[2][2] = { { 0x5u, 0x7u }, { 0xfffffffeu, 0x3u } };
   static const UINT16 indices[3] = { 2u, 3u, 4u };
   const struct d12p_pso_dxil *vs = d12p_sm6_find("sm68_start_vertex_vs");
   const struct d12p_pso_dxil *ps = d12p_sm6_find("sm68_start_vertex_ps");
   DXGI_FORMAT fmt = DXGI_FORMAT_R32G32_UINT;
   D12P_DRAW_PASS pass;
   D12P_SM67_RT rt[2];
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   D3D12_INDEX_BUFFER_VIEW ibv;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   ID3D12Resource *ib = NULL;
   UINT32 pix[2][D12P_SM67_RT_SIZE * D12P_SM67_RT_SIZE * 4u];
   const char *stage = "rs";
   char why[192] = "";
   HRESULT rs_hr = E_FAIL, pass_hr = E_FAIL, target_hr[2] = { E_FAIL, E_FAIL }, pso_hr = E_FAIL, ib_hr = E_FAIL;
   int ok = 1;

   memset(rt, 0, sizeof(rt));
   memset(pix, 0, sizeof(pix));
   memset(&pass, 0, sizeof(pass));
   if (!d12p_sm6_begin(dev, test, D12P_SM68_MIN, NULL))
      return;
   if (!d12p_sm6_level_begin(dev, test))
      return;
   pass_hr = d12p_draw_pass_create(dev, &pass);
   for (unsigned r = 0; r < 2u; r++) {
      stage = "target";
      if (SUCCEEDED(pass_hr))
         target_hr[r] = d12p_sm67_rt_create(dev, fmt, &rt[r], &stage);
   }
   if (SUCCEEDED(pass_hr))
      ib_hr = d12p_draw_upload(dev, indices, sizeof(indices), &ib);
   if (SUCCEEDED(pass_hr))
      d12p_gfx_fill_ia_rs(&ver);
   if (SUCCEEDED(pass_hr))
      rs_hr = d12p_gfx_rs_line("D12P-SM6", idx, test, "rs", dev, &ver, &rs, why, sizeof(why));
   if (SUCCEEDED(rs_hr)) {
      pso_hr = d12p_sm67_gfx_pso(dev, rs, vs, ps, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE, fmt, &pso);
      printf("D12P-SM6 a%u test=%s stage=pso hr=0x%08lx\n", idx, test, (unsigned long)pso_hr);
   }
   if (FAILED(pass_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=pass hr=0x%08lx", (unsigned long)pass_hr);
   } else if (FAILED(target_hr[0]) || FAILED(target_hr[1])) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=target hr=0x%08lx,0x%08lx", (unsigned long)target_hr[0],
               (unsigned long)target_hr[1]);
   } else if (FAILED(ib_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=ib hr=0x%08lx", (unsigned long)ib_hr);
   } else if (FAILED(rs_hr)) {
      ok = 0;
   } else if (FAILED(pso_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=pso hr=0x%08lx", (unsigned long)pso_hr);
   }

   if (ok) {
      ID3D12GraphicsCommandList *cl = pass.list;

      memset(&ibv, 0, sizeof(ibv));
      ibv.BufferLocation = ib->lpVtbl->GetGPUVirtualAddress(ib);
      ibv.SizeInBytes = (UINT)sizeof(indices);
      ibv.Format = DXGI_FORMAT_R16_UINT;
      for (unsigned r = 0; r < 2u; r++) {
         d12p_sm67_rt_begin(cl, &rt[r]);
         cl->lpVtbl->SetGraphicsRootSignature(cl, rs);
         cl->lpVtbl->SetPipelineState(cl, pso);
         cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
         if (r == 0u) {
            cl->lpVtbl->DrawInstanced(cl, 3, 1, 5, 7);
         } else {
            cl->lpVtbl->IASetIndexBuffer(cl, &ibv);
            cl->lpVtbl->DrawIndexedInstanced(cl, 3, 1, 0, -2, 3);
         }
         d12p_sm67_rt_copy(cl, &rt[r]);
      }
      {
         D12P_CMD_RUN exec;
         HRESULT close_hr = cl->lpVtbl->Close(cl);

         memset(&exec, 0, sizeof(exec));
         d12p_cmd_execute_wait(dev, pass.queue, cl, &exec);
         printf("D12P-SM6 a%u test=%s stage=run close_hr=0x%08lx fence_hr=0x%08lx wait=%lu\n", idx, test,
                (unsigned long)close_hr, (unsigned long)exec.fence_hr, (unsigned long)exec.wait);
         if (FAILED(close_hr) || exec.wait != WAIT_OBJECT_0) {
            ok = 0;
            snprintf(why, sizeof(why), "stage=run close_hr=0x%08lx wait=%lu", (unsigned long)close_hr,
                     (unsigned long)exec.wait);
         }
      }
   }
   if (ok) {
      for (unsigned r = 0; r < 2u && ok; r++)
         if (!d12p_sm67_rt_read(&rt[r], pix[r])) {
            ok = 0;
            snprintf(why, sizeof(why), "stage=read round=%u", r);
         }
   }
   if (ok) {
      for (unsigned r = 0; r < 2u; r++) {
         const UINT32 *px = &pix[r][(1u * D12P_SM67_RT_SIZE + 1u) * 4u];

         for (unsigned c = 0; c < 2u; c++) {
            if (px[c] != want[r][c]) {
               ok = 0;
               snprintf(why, sizeof(why), "round=%u field=%s got=0x%08lx want=0x%08lx", r,
                        c == 0u ? "start_vertex" : "start_instance", (unsigned long)px[c],
                        (unsigned long)want[r][c]);
               break;
            }
         }
      }
   }
   printf("D12P-SM6 a%u test=%s pixel11=(0x%08lx,0x%08lx),(0x%08lx,0x%08lx) want=(0x%08lx,0x%08lx),(0x%08lx,0x%08lx)\n",
          idx, test, (unsigned long)pix[0][(1u * D12P_SM67_RT_SIZE + 1u) * 4u],
          (unsigned long)pix[0][(1u * D12P_SM67_RT_SIZE + 1u) * 4u + 1u],
          (unsigned long)pix[1][(1u * D12P_SM67_RT_SIZE + 1u) * 4u],
          (unsigned long)pix[1][(1u * D12P_SM67_RT_SIZE + 1u) * 4u + 1u], (unsigned long)want[0][0],
          (unsigned long)want[0][1], (unsigned long)want[1][0], (unsigned long)want[1][1]);
   d12p_test(test, ok, ok ? "" : why);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (ib != NULL)
      ib->lpVtbl->Release(ib);
   for (unsigned r = 0; r < 2u; r++)
      d12p_sm67_rt_destroy(&rt[r]);
   d12p_draw_pass_destroy(&pass);
}

/*
 * 表 1 的三角形（屏幕坐标 (0,0)、(4,0)、(0,4)，三个顶点的 w 是 1、4、1）上像素中心
 * (cx, cy) 的非透视重心：v0 是 1 - cx/4 - cy/4，v1 是 cx/4，v2 是 cy/4。用 double 算，
 * 与编写者的期望脚本同一算式；与着色器读回的 float 比较时允许最后一次舍入的差异。
 */
static void
d12p_sm6_bary_affine(double cx, double cy, double b[3])
{
   b[1] = cx / 4.0;
   b[2] = cy / 4.0;
   b[0] = 1.0 - b[1] - b[2];
}

/* 透视重心：三个权重各除以顶点的 w（表 1 是 1、4、1）再归一化 */
static void
d12p_sm6_bary_persp(const double np[3], double b[3])
{
   static const double w[3] = { 1.0, 4.0, 1.0 };
   double s;

   for (unsigned i = 0; i < 3u; i++)
      b[i] = np[i] / w[i];
   s = b[0] + b[1] + b[2];
   for (unsigned i = 0; i < 3u; i++)
      b[i] /= s;
}

/* 三个分量的降序下标，写成 "021" 这样的三个字符；相等时先出现的下标在前 */
static void
d12p_sm6_order3(const float b[3], char *out)
{
   int idx[3] = { 0, 1, 2 };

   for (unsigned i = 0; i < 2u; i++)
      for (unsigned j = 0; j < 2u - i; j++)
         if (b[idx[j]] < b[idx[j + 1]]) {
            const int t = idx[j];

            idx[j] = idx[j + 1];
            idx[j + 1] = t;
         }
   for (unsigned i = 0; i < 3u; i++)
      out[i] = (char)('0' + idx[i]);
   out[3] = '\0';
}

/*
 * sm61_bary：4x4、R32G32B32A32_UINT 的离屏目标上画表 1 的三角形，视口 (0,0,4,4)，
 * 清除值 0；两条管线，像素着色器分别按透视与非透视读 SV_Barycentrics 并写成四个 32 位。
 * 内部像素（cx + cy < 4）的三个分量的降序次序与表 2 的 order 一列比，读数与期望的差
 * 逐个写一行；非透视一组的 (0,0) 与 (1,1) 两个像素有相等的分量，不判次序。外部像素
 * 保持清除值 0，边上的四个像素只记录。判定不设插值误差的门槛：内部像素相邻两个分量
 * 至少差 0.0435（表 2 的 margin 一列），远大于 fp32 的舍入。
 */
static void
d12p_sm61_bary(unsigned idx, ID3D12Device *dev)
{
   static const char *const test = "sm61_bary";
   static const char *const names[2] = { "sm61_bary_ps", "sm61_bary_np_ps" };
   static const char *const modes[2] = { "p", "np" };
   const struct d12p_pso_dxil *vs = d12p_sm6_find("sm61_bary_vs");
   const DXGI_FORMAT fmt = DXGI_FORMAT_R32G32B32A32_UINT;
   D12P_DRAW_PASS pass;
   D12P_SM67_RT rt[2];
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso[2] = { NULL, NULL };
   UINT32 pix[2][D12P_SM67_RT_SIZE * D12P_SM67_RT_SIZE * 4u];
   double maxdiff = 0.0;
   const char *stage = "rs";
   char why[192] = "";
   HRESULT pass_hr = E_FAIL, rs_hr = E_FAIL, target_hr[2] = { E_FAIL, E_FAIL }, pso_hr[2] = { E_FAIL, E_FAIL };
   int ok = 1;

   memset(rt, 0, sizeof(rt));
   memset(pix, 0, sizeof(pix));
   memset(&pass, 0, sizeof(pass));
   if (!d12p_sm6_begin(dev, test, 0x61u, "BarycentricsSupported"))
      return;
   if (!d12p_sm6_level_begin(dev, test))
      return;
   pass_hr = d12p_draw_pass_create(dev, &pass);
   for (unsigned r = 0; r < 2u; r++) {
      stage = "target";
      if (SUCCEEDED(pass_hr))
         target_hr[r] = d12p_sm67_rt_create(dev, fmt, &rt[r], &stage);
   }
   if (SUCCEEDED(pass_hr))
      d12p_gfx_fill_ia_rs(&ver);
   if (SUCCEEDED(pass_hr))
      rs_hr = d12p_gfx_rs_line("D12P-SM6", idx, test, "rs", dev, &ver, &rs, why, sizeof(why));
   if (SUCCEEDED(rs_hr)) {
      for (unsigned r = 0; r < 2u; r++) {
         pso_hr[r] = d12p_sm67_gfx_pso(dev, rs, vs, d12p_sm6_find(names[r]),
                                      D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE, fmt, &pso[r]);
         printf("D12P-SM6 a%u test=%s item=%s stage=pso hr=0x%08lx\n", idx, test, names[r],
                (unsigned long)pso_hr[r]);
      }
   }
   if (FAILED(pass_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=pass hr=0x%08lx", (unsigned long)pass_hr);
   } else if (FAILED(target_hr[0]) || FAILED(target_hr[1])) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=target hr=0x%08lx,0x%08lx", (unsigned long)target_hr[0],
               (unsigned long)target_hr[1]);
   } else if (FAILED(rs_hr)) {
      ok = 0;
   } else if (FAILED(pso_hr[0]) || FAILED(pso_hr[1])) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=pso hr=0x%08lx,0x%08lx", (unsigned long)pso_hr[0],
               (unsigned long)pso_hr[1]);
   }

   if (ok) {
      ID3D12GraphicsCommandList *cl = pass.list;

      for (unsigned r = 0; r < 2u; r++) {
         d12p_sm67_rt_begin(cl, &rt[r]);
         cl->lpVtbl->SetGraphicsRootSignature(cl, rs);
         cl->lpVtbl->SetPipelineState(cl, pso[r]);
         cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
         cl->lpVtbl->DrawInstanced(cl, 3u, 1u, 0u, 0u);
         d12p_sm67_rt_copy(cl, &rt[r]);
      }
      {
         D12P_CMD_RUN exec;
         HRESULT close_hr = cl->lpVtbl->Close(cl);

         memset(&exec, 0, sizeof(exec));
         d12p_cmd_execute_wait(dev, pass.queue, cl, &exec);
         printf("D12P-SM6 a%u test=%s stage=run close_hr=0x%08lx fence_hr=0x%08lx wait=%lu\n", idx, test,
                (unsigned long)close_hr, (unsigned long)exec.fence_hr, (unsigned long)exec.wait);
         if (FAILED(close_hr) || exec.wait != WAIT_OBJECT_0) {
            ok = 0;
            snprintf(why, sizeof(why), "stage=run close_hr=0x%08lx wait=%lu", (unsigned long)close_hr,
                     (unsigned long)exec.wait);
         }
      }
   }
   if (ok) {
      for (unsigned r = 0; r < 2u && ok; r++)
         if (!d12p_sm67_rt_read(&rt[r], pix[r])) {
            ok = 0;
            snprintf(why, sizeof(why), "stage=read item=%s", names[r]);
         }
   }
   if (ok) {
      for (unsigned y = 0; y < D12P_SM67_RT_SIZE; y++) {
         for (unsigned x = 0; x < D12P_SM67_RT_SIZE; x++) {
            const double cx = (double)x + 0.5, cy = (double)y + 0.5;
            double np[3], pp[3];

            d12p_sm6_bary_affine(cx, cy, np);
            d12p_sm6_bary_persp(np, pp);
            for (unsigned r = 0; r < 2u; r++) {
               const double *want = r == 0u ? pp : np;
               const UINT32 *px = &pix[r][(y * D12P_SM67_RT_SIZE + x) * 4u];
               float got[3], wantf[3];
               char gord[4], word[4];

               for (unsigned c = 0; c < 3u; c++) {
                  got[c] = d12p_sm6_f32(px[c]);
                  wantf[c] = (float)want[c];
               }
               if (cx + cy < 4.0) {
                  printf("D12P-SM6 a%u test=%s px=(%u,%u) mode=%s got=0x%08lx,0x%08lx,0x%08lx "
                         "want=0x%08lx,0x%08lx,0x%08lx\n",
                         idx, test, x, y, modes[r], (unsigned long)px[0], (unsigned long)px[1],
                         (unsigned long)px[2], (unsigned long)d12p_sm6_f32_bits(wantf[0]),
                         (unsigned long)d12p_sm6_f32_bits(wantf[1]), (unsigned long)d12p_sm6_f32_bits(wantf[2]));
                  for (unsigned c = 0; c < 3u; c++) {
                     const double d = fabs((double)got[c] - want[c]);

                     if (d > maxdiff)
                        maxdiff = d;
                  }
                  d12p_sm6_order3(got, gord);
                  d12p_sm6_order3(wantf, word);
                  /* 非透视的 (0,0) 与 (1,1) 上两个分量相等，次序不判 */
                  if (r == 1u && ((x == 0u && y == 0u) || (x == 1u && y == 1u)))
                     continue;
                  if (strcmp(gord, word) != 0 && ok) {
                     ok = 0;
                     snprintf(why, sizeof(why), "px=(%u,%u) mode=%s order got=%s want=%s", x, y, modes[r],
                              gord, word);
                  }
               } else if (cx + cy == 4.0) {
                  printf("D12P-SM6 a%u test=%s px=(%u,%u) mode=%s edge=1 got=0x%08lx,0x%08lx,0x%08lx\n", idx,
                         test, x, y, modes[r], (unsigned long)px[0], (unsigned long)px[1], (unsigned long)px[2]);
               } else if (px[0] != 0u || px[1] != 0u || px[2] != 0u || px[3] != 0u) {
                  if (ok) {
                     ok = 0;
                     snprintf(why, sizeof(why), "px=(%u,%u) mode=%s field=outside got=0x%08lx,0x%08lx,0x%08lx,0x%08lx",
                              x, y, modes[r], (unsigned long)px[0], (unsigned long)px[1], (unsigned long)px[2],
                              (unsigned long)px[3]);
                  }
               }
            }
         }
      }
      printf("D12P-SM6 a%u test=%s maxdiff=%.9g\n", idx, test, maxdiff);
   }
   d12p_test(test, ok, ok ? "" : why);
   for (unsigned r = 0; r < 2u; r++) {
      if (pso[r] != NULL)
         pso[r]->lpVtbl->Release(pso[r]);
      d12p_sm67_rt_destroy(&rt[r]);
   }
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   d12p_draw_pass_destroy(&pass);
}

/*
 * sm61_attr_at_vertex：与 sm61_bary 同一个三角形与视口，两条管线。一条画进
 * R32G32B32A32_UINT 目标：前三个通道是 GetAttributeAtVertex(a, 0～2).x，第四个是平直插值
 * 的 a.x（首顶点的值）。另一条画进 R8G8B8A8_UNORM 目标：用透视重心与三个顶点的浮点
 * 属性重建插值与普通插值之差的绝对值乘 20。判定：内部像素的四个整数按位等于
 * 0x100、0x101、0x102、0x100；差乘 20 写进 8 位 UNORM 后为 0，即差小于 1/(2*255*20)
 * [参考: ext-src/vkd3d-proton/tests/d3d12_sm_advanced.c:955-957]。
 */
static void
d12p_sm61_attr_at_vertex(unsigned idx, ID3D12Device *dev)
{
   static const char *const test = "sm61_attr_at_vertex";
   static const UINT32 want4[4] = { 0x100u, 0x101u, 0x102u, 0x100u };
   const struct d12p_pso_dxil *vs = d12p_sm6_find("sm61_attr_vs");
   const DXGI_FORMAT fmt_int = DXGI_FORMAT_R32G32B32A32_UINT;
   const DXGI_FORMAT fmt_diff = DXGI_FORMAT_R8G8B8A8_UNORM;
   D12P_DRAW_PASS pass;
   D12P_SM67_RT rt[2];
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso[2] = { NULL, NULL };
   UINT32 pix[2][D12P_SM67_RT_SIZE * D12P_SM67_RT_SIZE * 4u];
   const char *stage = "rs";
   char why[192] = "";
   HRESULT pass_hr = E_FAIL, rs_hr = E_FAIL, target_hr[2] = { E_FAIL, E_FAIL }, pso_hr[2] = { E_FAIL, E_FAIL };
   int ok = 1;

   memset(rt, 0, sizeof(rt));
   memset(pix, 0, sizeof(pix));
   memset(&pass, 0, sizeof(pass));
   if (!d12p_sm6_begin(dev, test, 0x61u, "BarycentricsSupported"))
      return;
   if (!d12p_sm6_level_begin(dev, test))
      return;
   pass_hr = d12p_draw_pass_create(dev, &pass);
   for (unsigned r = 0; r < 2u; r++) {
      stage = "target";
      if (SUCCEEDED(pass_hr))
         target_hr[r] = d12p_sm67_rt_create(dev, r == 0u ? fmt_int : fmt_diff, &rt[r], &stage);
   }
   if (SUCCEEDED(pass_hr))
      d12p_gfx_fill_ia_rs(&ver);
   if (SUCCEEDED(pass_hr))
      rs_hr = d12p_gfx_rs_line("D12P-SM6", idx, test, "rs", dev, &ver, &rs, why, sizeof(why));
   if (SUCCEEDED(rs_hr)) {
      pso_hr[0] = d12p_sm67_gfx_pso(dev, rs, vs, d12p_sm6_find("sm61_attr_ps"),
                                    D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE, fmt_int, &pso[0]);
      pso_hr[1] = d12p_sm67_gfx_pso(dev, rs, vs, d12p_sm6_find("sm61_attr_diff_ps"),
                                    D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE, fmt_diff, &pso[1]);
      printf("D12P-SM6 a%u test=%s stage=pso hr=0x%08lx,0x%08lx\n", idx, test, (unsigned long)pso_hr[0],
             (unsigned long)pso_hr[1]);
   }
   if (FAILED(pass_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=pass hr=0x%08lx", (unsigned long)pass_hr);
   } else if (FAILED(target_hr[0]) || FAILED(target_hr[1])) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=target hr=0x%08lx,0x%08lx", (unsigned long)target_hr[0],
               (unsigned long)target_hr[1]);
   } else if (FAILED(rs_hr)) {
      ok = 0;
   } else if (FAILED(pso_hr[0]) || FAILED(pso_hr[1])) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=pso hr=0x%08lx,0x%08lx", (unsigned long)pso_hr[0],
               (unsigned long)pso_hr[1]);
   }

   if (ok) {
      ID3D12GraphicsCommandList *cl = pass.list;

      for (unsigned r = 0; r < 2u; r++) {
         d12p_sm67_rt_begin(cl, &rt[r]);
         cl->lpVtbl->SetGraphicsRootSignature(cl, rs);
         cl->lpVtbl->SetPipelineState(cl, pso[r]);
         cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
         cl->lpVtbl->DrawInstanced(cl, 3u, 1u, 0u, 0u);
         d12p_sm67_rt_copy(cl, &rt[r]);
      }
      {
         D12P_CMD_RUN exec;
         HRESULT close_hr = cl->lpVtbl->Close(cl);

         memset(&exec, 0, sizeof(exec));
         d12p_cmd_execute_wait(dev, pass.queue, cl, &exec);
         printf("D12P-SM6 a%u test=%s stage=run close_hr=0x%08lx fence_hr=0x%08lx wait=%lu\n", idx, test,
                (unsigned long)close_hr, (unsigned long)exec.fence_hr, (unsigned long)exec.wait);
         if (FAILED(close_hr) || exec.wait != WAIT_OBJECT_0) {
            ok = 0;
            snprintf(why, sizeof(why), "stage=run close_hr=0x%08lx wait=%lu", (unsigned long)close_hr,
                     (unsigned long)exec.wait);
         }
      }
   }
   if (ok) {
      if (!d12p_sm67_rt_read(&rt[0], pix[0]) || !d12p_sm67_rt_read_unorm8(&rt[1], pix[1])) {
         ok = 0;
         snprintf(why, sizeof(why), "stage=read");
      }
   }
   if (ok) {
      for (unsigned y = 0; y < D12P_SM67_RT_SIZE; y++) {
         for (unsigned x = 0; x < D12P_SM67_RT_SIZE; x++) {
            const double cx = (double)x + 0.5, cy = (double)y + 0.5;

            if (cx + cy >= 4.0)
               continue;
            {
               const UINT32 *pi = &pix[0][(y * D12P_SM67_RT_SIZE + x) * 4u];
               const UINT32 *pd = &pix[1][(y * D12P_SM67_RT_SIZE + x) * 4u];

               printf("D12P-SM6 a%u test=%s px=(%u,%u) got=0x%08lx,0x%08lx,0x%08lx,0x%08lx diff=%lu,%lu,%lu,%lu\n",
                      idx, test, x, y, (unsigned long)pi[0], (unsigned long)pi[1], (unsigned long)pi[2],
                      (unsigned long)pi[3], (unsigned long)pd[0], (unsigned long)pd[1], (unsigned long)pd[2],
                      (unsigned long)pd[3]);
               for (unsigned c = 0; c < 4u; c++) {
                  if (pi[c] != want4[c] && ok) {
                     ok = 0;
                     snprintf(why, sizeof(why), "px=(%u,%u) field=attr%u got=0x%08lx want=0x%08lx", x, y, c,
                              (unsigned long)pi[c], (unsigned long)want4[c]);
                  }
                  if (pd[c] != 0u && ok) {
                     ok = 0;
                     snprintf(why, sizeof(why), "px=(%u,%u) field=diff%u got=%lu want=0", x, y, c,
                              (unsigned long)pd[c]);
                  }
               }
            }
         }
      }
   }
   d12p_test(test, ok, ok ? "" : why);
   for (unsigned r = 0; r < 2u; r++) {
      if (pso[r] != NULL)
         pso[r]->lpVtbl->Release(pso[r]);
      d12p_sm67_rt_destroy(&rt[r]);
   }
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   d12p_draw_pass_destroy(&pass);
}

/*
 * sm61_bary_strip：4x4、R32G32B32A32_UINT 的目标上画四个顶点的三角形带，屏幕坐标
 * (0,0)、(0,4)、(4,0)、(4,4)，w 全为 1；顶点着色器把顶点号作为按顶点属性输出，
 * 像素着色器写 GetAttributeAtVertex(id, 0～2) 与 0。两个三角形的顶点次序按规范的
 * 次序表：第一个是 (0,1,2)，第二个是 (1,3,2) [参考:
 * ext-src/DirectXShaderCompiler.wiki/SV_Barycentrics.md 的 "Barycentric Coordinate Ordering"]。
 * cx + cy < 4 的像素属于第一个三角形，> 4 的属于第二个，等于 4 的四个像素只记录。
 */
static void
d12p_sm61_bary_strip(unsigned idx, ID3D12Device *dev)
{
   static const char *const test = "sm61_bary_strip";
   static const UINT32 want[2][3] = { { 0u, 1u, 2u }, { 1u, 3u, 2u } };
   const struct d12p_pso_dxil *vs = d12p_sm6_find("sm61_strip_vs");
   const struct d12p_pso_dxil *ps = d12p_sm6_find("sm61_strip_ps");
   const DXGI_FORMAT fmt = DXGI_FORMAT_R32G32B32A32_UINT;
   D12P_DRAW_PASS pass;
   D12P_SM67_RT rt;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   UINT32 pix[D12P_SM67_RT_SIZE * D12P_SM67_RT_SIZE * 4u];
   const char *stage = "rs";
   char why[192] = "";
   HRESULT pass_hr = E_FAIL, rs_hr = E_FAIL, target_hr = E_FAIL, pso_hr = E_FAIL;
   int ok = 1;

   memset(&rt, 0, sizeof(rt));
   memset(pix, 0, sizeof(pix));
   memset(&pass, 0, sizeof(pass));
   if (!d12p_sm6_begin(dev, test, 0x61u, "BarycentricsSupported"))
      return;
   if (!d12p_sm6_level_begin(dev, test))
      return;
   pass_hr = d12p_draw_pass_create(dev, &pass);
   stage = "target";
   if (SUCCEEDED(pass_hr))
      target_hr = d12p_sm67_rt_create(dev, fmt, &rt, &stage);
   if (SUCCEEDED(pass_hr))
      d12p_gfx_fill_ia_rs(&ver);
   if (SUCCEEDED(pass_hr))
      rs_hr = d12p_gfx_rs_line("D12P-SM6", idx, test, "rs", dev, &ver, &rs, why, sizeof(why));
   if (SUCCEEDED(rs_hr)) {
      pso_hr = d12p_sm67_gfx_pso(dev, rs, vs, ps, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE, fmt, &pso);
      printf("D12P-SM6 a%u test=%s stage=pso hr=0x%08lx\n", idx, test, (unsigned long)pso_hr);
   }
   if (FAILED(pass_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=pass hr=0x%08lx", (unsigned long)pass_hr);
   } else if (FAILED(target_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=target hr=0x%08lx", (unsigned long)target_hr);
   } else if (FAILED(rs_hr)) {
      ok = 0;
   } else if (FAILED(pso_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=pso hr=0x%08lx", (unsigned long)pso_hr);
   }

   if (ok) {
      ID3D12GraphicsCommandList *cl = pass.list;

      d12p_sm67_rt_begin(cl, &rt);
      cl->lpVtbl->SetGraphicsRootSignature(cl, rs);
      cl->lpVtbl->SetPipelineState(cl, pso);
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
      cl->lpVtbl->DrawInstanced(cl, 4u, 1u, 0u, 0u);
      d12p_sm67_rt_copy(cl, &rt);
      {
         D12P_CMD_RUN exec;
         HRESULT close_hr = cl->lpVtbl->Close(cl);

         memset(&exec, 0, sizeof(exec));
         d12p_cmd_execute_wait(dev, pass.queue, cl, &exec);
         printf("D12P-SM6 a%u test=%s stage=run close_hr=0x%08lx fence_hr=0x%08lx wait=%lu\n", idx, test,
                (unsigned long)close_hr, (unsigned long)exec.fence_hr, (unsigned long)exec.wait);
         if (FAILED(close_hr) || exec.wait != WAIT_OBJECT_0) {
            ok = 0;
            snprintf(why, sizeof(why), "stage=run close_hr=0x%08lx wait=%lu", (unsigned long)close_hr,
                     (unsigned long)exec.wait);
         }
      }
   }
   if (ok && !d12p_sm67_rt_read(&rt, pix)) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=read");
   }
   if (ok) {
      for (unsigned y = 0; y < D12P_SM67_RT_SIZE; y++) {
         for (unsigned x = 0; x < D12P_SM67_RT_SIZE; x++) {
            const double cx = (double)x + 0.5, cy = (double)y + 0.5;
            const UINT32 *px = &pix[(y * D12P_SM67_RT_SIZE + x) * 4u];
            int tri;

            if (cx + cy == 4.0) {
               printf("D12P-SM6 a%u test=%s px=(%u,%u) edge=1 got=0x%08lx,0x%08lx,0x%08lx\n", idx, test, x, y,
                      (unsigned long)px[0], (unsigned long)px[1], (unsigned long)px[2]);
               continue;
            }
            tri = cx + cy < 4.0 ? 0 : 1;
            for (unsigned c = 0; c < 3u; c++) {
               if (px[c] != want[tri][c] && ok) {
                  ok = 0;
                  snprintf(why, sizeof(why), "px=(%u,%u) tri=%d field=v%u got=0x%08lx want=0x%08lx", x, y, tri, c,
                           (unsigned long)px[c], (unsigned long)want[tri][c]);
               }
            }
         }
      }
      printf("D12P-SM6 a%u test=%s t0=0x%08lx,0x%08lx,0x%08lx t1=0x%08lx,0x%08lx,0x%08lx\n", idx, test,
             (unsigned long)pix[0], (unsigned long)pix[1], (unsigned long)pix[2],
             (unsigned long)pix[((3u * D12P_SM67_RT_SIZE + 3u) * 4u)],
             (unsigned long)pix[((3u * D12P_SM67_RT_SIZE + 3u) * 4u) + 1u],
             (unsigned long)pix[((3u * D12P_SM67_RT_SIZE + 3u) * 4u) + 2u]);
   }
   d12p_test(test, ok, ok ? "" : why);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   d12p_sm67_rt_destroy(&rt);
   d12p_draw_pass_destroy(&pass);
}

/*
 * sm68_cmp_sampler_bias 的 λ：λbase 由梯度或显式 LOD 算出，再加上采样器的
 * MipLODBias。点 mip 过滤取最近的一级，钳制在 [0, 6]。梯度 (1/64, 0)、(0, 1/64) 在
 * 64x64 上给出 λbase = log2(1) = 0，显式 LOD 0 的 λbase 也是 0，因此三笔的级都是 1。
 */
static unsigned
d12p_sm68_bias_level(double grad_x, double grad_y, unsigned w, unsigned h, double lod, double bias)
{
   const double gx = fabs(grad_x * (double)w);
   const double gy = fabs(grad_y * (double)h);
   const double base = gx > gy ? gx : gy;
   double lam = (base > 0.0 ? log2(base) : 0.0) + lod + bias;

   if (lam < 0.0)
      lam = 0.0;
   if (lam > (double)(D12P_SM68_CMP_MIPS - 1u))
      lam = (double)(D12P_SM68_CMP_MIPS - 1u);
   return (unsigned)(lam + 0.5);
}

/* sm68_cmp_sampler_bias 的纹素：第 i 级全填 (i + 1) * 0.1，与 sm68_cmp 同一图样 */
static UINT32
d12p_sm6_want_cmp_bias_fill(unsigned mip, unsigned x, unsigned y)
{
   (void)x;
   (void)y;
   return d12p_sm6_f32_bits((float)(mip + 1u) * 0.1f);
}

/*
 * sm68_cmp_sampler_bias：与 sm68_cmp 同一张 64x64、七级 R32_FLOAT 的纹理（第 i 级
 * 全填 (i + 1) * 0.1），比较采样器点过滤、LESS、MipLODBias = 1，参考值 0.15；另一个
 * 点采样器同样 MipLODBias = 1。写三项：SampleCmpGrad 的梯度 1/64、SampleGrad 的同一
 * 梯度、SampleCmpLevel 的 LOD 0。三笔的 λbase 都是 0，加偏置后是 1，取第 1 级的 0.2：
 * 两次比较通过（写 1），SampleGrad 读到 0.2（0x3e4ccccd）。不含偏置时是第 0 级的 0.1，
 * 三笔的结果是 0、0x3dcccccd、0。
 */
static void
d12p_sm68_cmp_sampler_bias(unsigned idx, ID3D12Device *dev)
{
   static const char *const test = "sm68_cmp_sampler_bias";
   const unsigned lv_grad = d12p_sm68_bias_level(1.0 / 64.0, 0.0, D12P_SM68_CMP_SIZE, D12P_SM68_CMP_SIZE, 0.0, 1.0);
   const unsigned lv_grad_y = d12p_sm68_bias_level(0.0, 1.0 / 64.0, D12P_SM68_CMP_SIZE, D12P_SM68_CMP_SIZE, 0.0, 1.0);
   const unsigned lv_level = d12p_sm68_bias_level(0.0, 0.0, D12P_SM68_CMP_SIZE, D12P_SM68_CMP_SIZE, 0.0, 1.0);
   const float ref = 0.15f;
   static const UINT32 consts[4] = { 0u, 0u, 0u, 0u };
   float want[3];
   D3D12_RESOURCE_DESC desc;
   D3D12_SAMPLER_DESC sd;
   ID3D12Resource *tex = NULL;
   D12P_SM6_TEX t;
   const char *stage = "begin";
   UINT32 words[3] = { 0u, 0u, 0u };
   char why[192] = "";
   HRESULT hr;
   int ok = 1;

   /* 两个梯度的两个分量给出同一级；不一致时取大的，读数的核对会因此失败并写出两个级 */
   want[0] = ref < (float)(lv_grad + 1u) * 0.1f ? 1.0f : 0.0f;
   want[1] = (float)(lv_grad + 1u) * 0.1f;
   want[2] = ref < (float)(lv_level + 1u) * 0.1f ? 1.0f : 0.0f;
   if (lv_grad != lv_grad_y) {
      ok = 0;
      snprintf(why, sizeof(why), "field=lambda got=%u,%u want=same", lv_grad, lv_grad_y);
   }
   if (!d12p_sm6_begin(dev, test, D12P_SM68_MIN, "SampleCmpGradientAndBiasSupported"))
      return;
   if (!d12p_sm6_level_begin(dev, test))
      return;
   if (!ok) {
      d12p_test(test, 0, why);
      return;
   }
   hr = d12p_sm6_tex_begin_n(dev, test, 3ull * 4u, 2u, &t, &stage);
   if (SUCCEEDED(hr)) {
      d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, D12P_SM68_CMP_SIZE, D12P_SM68_CMP_SIZE, 1,
                            D12P_SM68_CMP_MIPS, DXGI_FORMAT_R32_FLOAT, 1, D3D12_RESOURCE_FLAG_NONE);
      stage = "texture";
      hr = d12p_sm6_tex_upload(dev, t.pass.list, &desc, d12p_sm6_want_cmp_bias_fill, &tex, &t.upload);
   }
   if (SUCCEEDED(hr)) {
      ID3D12GraphicsCommandList *cl = t.pass.list;

      d12p_sm6_srv_tex2d(dev, tex, DXGI_FORMAT_R32_FLOAT, D12P_SM68_CMP_MIPS, d12p_bind_slot(t.cpu, 0u, t.inc));
      memset(&sd, 0, sizeof(sd));
      sd.Filter = D3D12_FILTER_COMPARISON_MIN_MAG_MIP_POINT;
      sd.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
      sd.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
      sd.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
      sd.MipLODBias = 1.0f;
      sd.MaxAnisotropy = 1;
      sd.ComparisonFunc = D3D12_COMPARISON_FUNC_LESS;
      sd.MinLOD = 0.0f;
      sd.MaxLOD = D3D12_FLOAT32_MAX;
      dev->lpVtbl->CreateSampler(dev, &sd, d12p_bind_slot(t.shcpu, 0u, t.sinc));
      /* 槽 1：普通点采样器，同样带偏置 1 */
      sd.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
      sd.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
      dev->lpVtbl->CreateSampler(dev, &sd, d12p_bind_slot(t.shcpu, 1u, t.sinc));
      d12p_sm6_tex_bind(cl, &t, consts);
      d12p_compute_transition(cl, t.out, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
      cl->lpVtbl->Dispatch(cl, 1u, 1u, 1u);
      stage = "run";
      if (!d12p_sm6_tex_finish(idx, test, dev, &t, words, 3u, why, sizeof(why)))
         ok = 0;
   } else {
      ok = 0;
      snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)hr);
   }
   if (ok) {
      if (d12p_sm6_f32(words[0]) != want[0] || d12p_sm6_f32(words[1]) != want[1] ||
          d12p_sm6_f32(words[2]) != want[2]) {
         ok = 0;
         snprintf(why, sizeof(why),
                  "field=readings got=0x%08lx,0x%08lx,0x%08lx want=0x%08lx,0x%08lx,0x%08lx "
                  "(bias ignored: 0x%08lx,0x%08lx,0x%08lx)",
                  (unsigned long)words[0], (unsigned long)words[1], (unsigned long)words[2],
                  (unsigned long)d12p_sm6_f32_bits(want[0]), (unsigned long)d12p_sm6_f32_bits(want[1]),
                  (unsigned long)d12p_sm6_f32_bits(want[2]), (unsigned long)d12p_sm6_f32_bits(0.0f),
                  (unsigned long)d12p_sm6_f32_bits((float)(0u + 1u) * 0.1f), (unsigned long)d12p_sm6_f32_bits(0.0f));
      }
   }
   printf("D12P-SM6 a%u test=%s level=%u got=0x%08lx,0x%08lx,0x%08lx want=0x%08lx,0x%08lx,0x%08lx\n", idx, test,
          lv_grad, (unsigned long)words[0], (unsigned long)words[1], (unsigned long)words[2],
          (unsigned long)d12p_sm6_f32_bits(want[0]), (unsigned long)d12p_sm6_f32_bits(want[1]),
          (unsigned long)d12p_sm6_f32_bits(want[2]));
   d12p_test(test, ok, ok ? "" : why);
   d12p_sm6_tex_end(&t);
   if (tex != NULL)
      tex->lpVtbl->Release(tex);
}

/* sm67_raw_gather64 的图样：4x4、R32G32_UINT，纹素的低、高两个 32 位是
 * (0x300 + y * 4 + x, 0xbeef0000 + y * 4 + x) */
static UINT64
d12p_sm6_want_raw_gather64_fill(unsigned mip, unsigned x, unsigned y)
{
   (void)mip;
   return ((UINT64)(0xbeef0000u + y * 4u + x) << 32) | (UINT64)(0x300u + y * 4u + x);
}

/* sm67_raw_gather64 的四个值：次序与 sm67_raw_gather 相同，(1,2)、(2,2)、(2,1)、(1,1) */
static UINT64
d12p_sm6_want_raw_gather64(unsigned i)
{
   static const unsigned xy[4][2] = { { 1u, 2u }, { 2u, 2u }, { 2u, 1u }, { 1u, 1u } };

   if (i >= 4u)
      return 0ull;
   return d12p_sm6_want_raw_gather64_fill(0u, xy[i][0], xy[i][1]);
}

/*
 * sm67_raw_gather64：4x4、R32G32_UINT 的纹理，Texture2D<uint64_t> 的 GatherRaw 取
 * uv (0.5, 0.5) 处 2x2 的四个 64 位值（点采样把 uv 落到纹素 (1,1) 起的方框），
 * 四个 64 位写成 32 个字节，逐值比对。64 位一个纹素的原始 gather 用两次 32 位
 * gather 拼出（dxil_sampling.cpp 的 raw_gather64），这里只核对结果。
 */
static void
d12p_sm67_raw_gather64(unsigned idx, ID3D12Device *dev)
{
   static const char *const test = "sm67_raw_gather64";
   static const UINT32 consts[4] = { 0u, 0u, 0u, 0u };
   D3D12_RESOURCE_DESC desc;
   ID3D12Resource *tex = NULL;
   D12P_SM6_TEX t;
   const char *stage = "begin";
   UINT32 words[8] = { 0u };
   char why[192] = "";
   HRESULT hr;
   int ok = 1;

   if (!d12p_sm6_begin(dev, test, D12P_SM67_MIN, "AdvancedTextureOpsSupported"))
      return;
   if (!d12p_sm6_begin(dev, test, D12P_SM67_MIN, "Int64ShaderOps"))
      return;
   if (!d12p_sm6_level_begin(dev, test))
      return;
   hr = d12p_sm6_tex_begin(dev, test, 8ull * 4u, &t, &stage);
   if (SUCCEEDED(hr)) {
      d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, 4, 4, 1, 1, DXGI_FORMAT_R32G32_UINT, 1,
                            D3D12_RESOURCE_FLAG_NONE);
      stage = "texture";
      hr = d12p_sm6_tex_upload_u64(dev, t.pass.list, &desc, d12p_sm6_want_raw_gather64_fill, &tex, &t.upload);
   }
   if (SUCCEEDED(hr)) {
      d12p_sm6_srv_tex2d(dev, tex, DXGI_FORMAT_R32G32_UINT, 1, d12p_bind_slot(t.cpu, 0u, t.inc));
      d12p_sm6_tex_bind(t.pass.list, &t, consts);
      d12p_compute_transition(t.pass.list, t.out, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
      t.pass.list->lpVtbl->Dispatch(t.pass.list, 1u, 1u, 1u);
      stage = "run";
      if (!d12p_sm6_tex_finish(idx, test, dev, &t, words, 8u, why, sizeof(why)))
         ok = 0;
   } else {
      ok = 0;
      snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)hr);
   }
   if (ok) {
      for (unsigned i = 0; i < 4u; i++) {
         const UINT64 got = ((UINT64)words[i * 2u + 1u] << 32) | (UINT64)words[i * 2u];

         if (got != d12p_sm6_want_raw_gather64(i)) {
            ok = 0;
            snprintf(why, sizeof(why), "index=%u got=0x%08lx%08lx want=0x%08lx%08lx", i,
                     (unsigned long)words[i * 2u + 1u], (unsigned long)words[i * 2u],
                     (unsigned long)(d12p_sm6_want_raw_gather64(i) >> 32),
                     (unsigned long)d12p_sm6_want_raw_gather64(i));
            break;
         }
      }
   }
   printf("D12P-SM6 a%u test=%s got=0x%08lx%08lx,0x%08lx%08lx,0x%08lx%08lx,0x%08lx%08lx\n", idx, test,
          (unsigned long)words[1], (unsigned long)words[0], (unsigned long)words[3], (unsigned long)words[2],
          (unsigned long)words[5], (unsigned long)words[4], (unsigned long)words[7], (unsigned long)words[6]);
   d12p_test(test, ok, ok ? "" : why);
   d12p_sm6_tex_end(&t);
   if (tex != NULL)
      tex->lpVtbl->Release(tex);
}

/* sm67_msaa_uav_rect 的期望：矩形内的每个采样是 0xabcd；其余按 sm67_msaa_uav 的图样
 * ((y * 8 + x) << 4) | s，像素 (0, 0) 的采样 0 另加 0x10000 */
static UINT32
d12p_sm6_want_msaa_rect(UINT64 i)
{
   const unsigned pixel = (unsigned)(i / D12P_SM67_MSAA_SAMPLES);
   const unsigned sample = (unsigned)(i % D12P_SM67_MSAA_SAMPLES);
   const unsigned x = pixel % D12P_SM67_MSAA_SIZE;
   const unsigned y = pixel / D12P_SM67_MSAA_SIZE;

   if (x >= 2u && x < 6u && y >= 2u && y < 5u)
      return 0xabcdu;
   if (x == 0u && y == 0u && sample == 0u)
      return 0x10000u;
   return ((y * D12P_SM67_MSAA_SIZE + x) << 4u) | sample;
}

/*
 * sm67_msaa_uav_rect：照 sm67_msaa_uav 先写 4 倍、8x8 纹理的全部采样（图样
 * ((y * 8 + x) << 4) | s，像素 (0, 0) 的采样 0 加 0x10000），再对同一个 UAV 用
 * ClearUnorderedAccessViewUint 值 0xabcd、一个矩形 left=2 top=2 right=6 bottom=5；
 * 矩形覆盖 12 个纹素 × 4 个采样。转成着色器资源后用 Texture2DMS<uint, 4> 读回逐采样比，
 * 第一个不符的纹素、采样、期望与实际写进原因。
 */
static void
d12p_sm67_msaa_uav_rect(unsigned idx, ID3D12Device *dev)
{
   static const char *const test = "sm67_msaa_uav_rect";
   static const UINT32 consts[4] = { 0u, 0u, 0u, 0u };
   static const UINT32 clear[4] = { 0xabcdu, 0u, 0u, 0u };
   static const D3D12_RECT rect = { 2, 2, 6, 5 };
   D3D12_RESOURCE_DESC desc;
   const struct d12p_pso_dxil *read_sh = d12p_sm6_find("sm67_msaa_uav_read");
   ID3D12Resource *tex = NULL;
   D12P_SM6_TEX t;
   ID3D12PipelineState *read_pso = NULL;
   ID3D12DescriptorHeap *clear_heap = NULL;
   D3D12_CPU_DESCRIPTOR_HANDLE clear_slot = { 0 };
   const char *stage = "begin";
   UINT32 words[D12P_SM67_MSAA_WORDS];
   char why[192] = "";
   HRESULT hr;
   int ok = 1;

   memset(words, 0, sizeof(words));
   if (!d12p_sm6_begin(dev, test, D12P_SM67_MIN, "WriteableMSAATexturesSupported"))
      return;
   if (!d12p_sm6_level_begin(dev, test))
      return;
   hr = d12p_sm6_tex_begin(dev, "sm67_msaa_uav_write", (UINT64)D12P_SM67_MSAA_WORDS * 4u, &t, &stage);
   if (SUCCEEDED(hr)) {
      stage = "texture";
      d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, D12P_SM67_MSAA_SIZE, D12P_SM67_MSAA_SIZE,
                            1, 1, DXGI_FORMAT_R32_UINT, D12P_SM67_MSAA_SAMPLES,
                            D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS | D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
      hr = d12p_tex_committed(dev, &desc, &tex);
      if (SUCCEEDED(hr) && tex == NULL)
         hr = E_FAIL;
   }
   if (SUCCEEDED(hr)) {
      stage = "read_pso";
      if (!d12p_pso_container_ok(read_sh))
         hr = E_FAIL;
      else
         hr = d12p_pso_open_cs(dev, t.rs, read_sh, &read_pso);
      if (SUCCEEDED(hr) && read_pso == NULL)
         hr = E_FAIL;
   }
   /*
    * 清除用的 CPU 视图句柄取自一个不可着色可见的堆：这个入口要 CPU 句柄来自 CPU 可见
    * 的堆、GPU 句柄来自当前设的着色可见堆，两者描述同一个视图（把着色可见堆的 CPU
    * 句柄传进来时，调试层报 INVALID_DESCRIPTOR_HANDLE）。
    */
   if (SUCCEEDED(hr)) {
      D3D12_CPU_DESCRIPTOR_HANDLE clear_start;

      memset(&clear_start, 0, sizeof(clear_start));
      stage = "clear_heap";
      hr = d12p_bind_create(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1u, D3D12_DESCRIPTOR_HEAP_FLAG_NONE,
                            &clear_heap);
      if (SUCCEEDED(hr) && clear_heap != NULL)
         ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(clear_heap, &clear_start);
      else
         hr = E_FAIL;
      clear_slot = clear_start;
      d12p_sm6_uav_tex2dms(dev, tex, DXGI_FORMAT_R32_UINT, clear_slot);
   }
   if (SUCCEEDED(hr)) {
      ID3D12GraphicsCommandList *cl = t.pass.list;
      D3D12_RESOURCE_BARRIER uav_barrier;

      d12p_sm6_uav_tex2dms(dev, tex, DXGI_FORMAT_R32_UINT, d12p_bind_slot(t.cpu, 2u, t.inc));
      d12p_sm6_srv_tex2dms(dev, NULL, DXGI_FORMAT_R32_UINT, d12p_bind_slot(t.cpu, 0u, t.inc));
      d12p_sm6_srv_tex2dms(dev, tex, DXGI_FORMAT_R32_UINT, d12p_bind_slot(t.cpu, 3u, t.inc));
      d12p_compute_transition(cl, tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
      d12p_compute_transition(cl, t.out, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
      d12p_sm6_tex_bind(cl, &t, consts);
      cl->lpVtbl->Dispatch(cl, 1u, 1u, 1u);
      memset(&uav_barrier, 0, sizeof(uav_barrier));
      uav_barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
      uav_barrier.UAV.pResource = tex;
      cl->lpVtbl->ResourceBarrier(cl, 1, &uav_barrier);
      /* 带矩形的清除：GPU 视图句柄取当前堆里的槽 2，CPU 句柄是同一个视图在 CPU 可见堆里的描述符 */
      cl->lpVtbl->ClearUnorderedAccessViewUint(cl, d12p_compute_gpu_slot(t.gpu, 2u, t.inc), clear_slot, tex, clear, 1u,
                                               &rect);
      cl->lpVtbl->ResourceBarrier(cl, 1, &uav_barrier);
      d12p_compute_transition(cl, tex, D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                              D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
      cl->lpVtbl->SetPipelineState(cl, read_pso);
      cl->lpVtbl->SetComputeRootDescriptorTable(cl, 0, d12p_compute_gpu_slot(t.gpu, 3u, t.inc));
      cl->lpVtbl->Dispatch(cl, 1u, 1u, 1u);
      stage = "run";
      if (!d12p_sm6_tex_finish(idx, test, dev, &t, words, D12P_SM67_MSAA_WORDS, why, sizeof(why)))
         ok = 0;
   } else {
      ok = 0;
      snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)hr);
   }
   if (ok) {
      for (unsigned i = 0; i < D12P_SM67_MSAA_WORDS; i++) {
         if (words[i] != d12p_sm6_want_msaa_rect(i)) {
            ok = 0;
            snprintf(why, sizeof(why), "pixel=(%u,%u) sample=%u got=0x%08lx want=0x%08lx",
                     (i / D12P_SM67_MSAA_SAMPLES) % D12P_SM67_MSAA_SIZE,
                     (i / D12P_SM67_MSAA_SAMPLES) / D12P_SM67_MSAA_SIZE, i % D12P_SM67_MSAA_SAMPLES,
                     (unsigned long)words[i], (unsigned long)d12p_sm6_want_msaa_rect(i));
            break;
         }
      }
   }
   printf("D12P-SM6 a%u test=%s rect=(2,2,6,5) inside=(2,2)s0=0x%08lx outside=(1,1)s3=0x%08lx\n", idx, test,
          (unsigned long)words[((2u * D12P_SM67_MSAA_SIZE + 2u) * D12P_SM67_MSAA_SAMPLES)],
          (unsigned long)words[((1u * D12P_SM67_MSAA_SIZE + 1u) * D12P_SM67_MSAA_SAMPLES) + 3u]);
   d12p_test(test, ok, ok ? "" : why);
   if (read_pso != NULL)
      read_pso->lpVtbl->Release(read_pso);
   d12p_sm6_tex_end(&t);
   if (tex != NULL)
      tex->lpVtbl->Release(tex);
   if (clear_heap != NULL)
      clear_heap->lpVtbl->Release(clear_heap);
}

/*
 * ---- 绑定层级 3 与着色器模型 6.9 的五项 ---------------------------------------
 * bt3_* 三项的前提是设备回答的 ResourceBindingTier 为 3：层级 2 要求 CBV 与 UAV 表里根签名
 * 定义的所有项在执行时都已填充，层级 3 只要求着色器执行时实际访问的项有效
 * [参考: ext-src/DirectX-Specs/d3d/ResourceBinding.md:2858-2867]。bt3_heap_srv_uav 与 bt3_heap_sampler 另要最高着色器模型不低于
 * 6.6（ResourceDescriptorHeap 与 SamplerDescriptorHeap 是 6.6 的语法）；sm69_* 两项要求
 * 6.9。前提不满足时打 SKIP 并把读到的取值写进原因；能力查询失败记失败：查不到不能当作
 * 满足，也不能当作通过。
 * bt3_heap_sampler 另要用采样器堆：适配器最高只到核心级时运行时在调用驱动之前拒绝采样器
 * 堆，与纹理项一样打 SKIP reason=core_level。
 * 根签名带 *_HEAP_DIRECTLY_INDEXED 标志时，SetDescriptorHeaps 必须在设根签名之前调用
 * [参考: ext-src/DirectX-Specs/d3d/HLSL_SM_6_6_DynamicResources.md 的
 * "SetDescriptorHeaps and Set*RootSignature" 一节]；本文件所有计算项都按先设堆、再设
 * 根签名的次序记录。
 * 这五项都不出画面，回读缓冲在 CPU 上比对。
 */

/* 原始缓冲的 SRV：R32_TYPELESS 加 RAW 标志，ByteAddressBuffer 按字节读。count 是 32 位
 * 元素的个数，即字节数除以 4。 */
static void
d12p_sm6_srv_raw(ID3D12Device *dev, ID3D12Resource *res, unsigned count, D3D12_CPU_DESCRIPTOR_HANDLE slot)
{
   D3D12_SHADER_RESOURCE_VIEW_DESC srv;

   memset(&srv, 0, sizeof(srv));
   srv.Format = DXGI_FORMAT_R32_TYPELESS;
   srv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
   srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
   srv.Buffer.FirstElement = 0;
   srv.Buffer.NumElements = count;
   srv.Buffer.StructureByteStride = 0;
   srv.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;
   dev->lpVtbl->CreateShaderResourceView(dev, res, &srv, slot);
}

/* 关闭列表、执行、等栅栏。成功返回 1；why 写失败的一步与正文。 */
static int
d12p_sm6_exec(unsigned idx, const char *test, ID3D12Device *dev, D12P_COMPUTE_PASS *pass, char *why, size_t whysz)
{
   ID3D12GraphicsCommandList *cl = pass->list;
   D12P_CMD_RUN exec;
   const HRESULT close_hr = cl->lpVtbl->Close(cl);

   memset(&exec, 0, sizeof(exec));
   d12p_cmd_execute_wait(dev, pass->queue, cl, &exec);
   printf("D12P-SM6 a%u test=%s stage=run close_hr=0x%08lx fence_hr=0x%08lx wait=%lu\n", idx, test,
          (unsigned long)close_hr, (unsigned long)exec.fence_hr, (unsigned long)exec.wait);
   if (FAILED(close_hr)) {
      snprintf(why, whysz, "stage=close hr=0x%08lx", (unsigned long)close_hr);
      return 0;
   }
   if (exec.wait != WAIT_OBJECT_0) {
      snprintf(why, whysz, "stage=wait wait=%lu fence_hr=0x%08lx", (unsigned long)exec.wait,
               (unsigned long)exec.fence_hr);
      return 0;
   }
   return 1;
}

/* 回读缓冲的 nwords 个双字。成功返回 1；没有写出的范围（只读）。 */
static int
d12p_sm6_read_words(ID3D12Resource *rb, UINT32 *dst, unsigned nwords)
{
   D3D12_RANGE all;
   D3D12_RANGE none = { 0, 0 }; /* 只读：没有写回 */
   void *p = NULL;
   HRESULT hr;

   all.Begin = 0;
   all.End = (SIZE_T)nwords * 4u;
   hr = rb->lpVtbl->Map(rb, 0, &all, &p);
   if (FAILED(hr) || p == NULL)
      return 0;
   memcpy(dst, p, (size_t)nwords * 4u);
   rb->lpVtbl->Unmap(rb, 0, &none);
   return 1;
}

/* 无参数、带直接索引标志的根签名与计算管线状态。flags 用 0x400（资源堆）或 0xC00
 * （资源堆与采样器堆）。stage 写出失败的一步。 */
static HRESULT
d12p_sm6_heap_open(ID3D12Device *dev, const char *shader, D3D12_ROOT_SIGNATURE_FLAGS flags,
                   ID3D12RootSignature **rs, ID3D12PipelineState **pso, const char **stage)
{
   const struct d12p_pso_dxil *sh = d12p_sm6_find(shader);
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   HRESULT hr;

   *rs = NULL;
   *pso = NULL;
   *stage = "container";
   if (!d12p_pso_container_ok(sh))
      return E_FAIL;
   memset(&ver, 0, sizeof(ver));
   ver.Version = D3D_ROOT_SIGNATURE_VERSION_1_1;
   ver.Desc_1_1.NumParameters = 0;
   ver.Desc_1_1.pParameters = NULL;
   ver.Desc_1_1.NumStaticSamplers = 0;
   ver.Desc_1_1.pStaticSamplers = NULL;
   ver.Desc_1_1.Flags = flags;
   *stage = "serialize";
   hr = d12p_pso_open_rs(dev, &ver, rs, stage);
   if (FAILED(hr) || *rs == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   *stage = "pso";
   hr = d12p_pso_open_cs(dev, *rs, sh, pso);
   if (FAILED(hr) || *pso == NULL) {
      (*rs)->lpVtbl->Release(*rs);
      *rs = NULL;
      return FAILED(hr) ? hr : E_FAIL;
   }
   return hr;
}

/* 一份输入缓冲（上传堆，直接作原始 SRV，槽 0）与输出缓冲（默认堆的原始 UAV，槽 1），
 * 根签名是两张单范围表（t0 的 SRV 与 u0 的 UAV）。派发一组、读回 out_words 个双字与
 * want 逐个比对。返回 1 表示全部相符。 */
static int
d12p_sm6_in_out(unsigned idx, ID3D12Device *dev, const char *test, const char *shader,
                const UINT32 *seed, unsigned seed_dwords, unsigned out_words, UINT32 (*want)(UINT64), char *why,
                size_t whysz)
{
   static const struct d12p_pso_span spans[] = {
      { D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1u, 0u, 0u },
      { D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1u, 0u, 0u },
   };
   const struct d12p_pso_dxil *sh = d12p_sm6_find(shader);
   const UINT64 in_bytes = (UINT64)seed_dwords * 4u;
   const UINT64 out_bytes = (UINT64)out_words * 4u;
   D12P_COMPUTE_PASS pass;
   ID3D12DescriptorHeap *heap = NULL;
   ID3D12Resource *in = NULL;
   ID3D12Resource *out = NULL;
   ID3D12Resource *rb = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   D3D12_DESCRIPTOR_RANGE1 ranges[2];
   D3D12_ROOT_PARAMETER1 params[2];
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   SIZE_T cpu = 0;
   UINT64 gpu = 0;
   UINT inc = 0;
   UINT32 got[16];
   const char *stage = "container";
   HRESULT pass_hr;
   HRESULT res_hr = E_FAIL;
   HRESULT map_hr = S_OK;
   HRESULT heap_hr = E_FAIL;
   HRESULT open_hr = E_FAIL;
   char whybuf[192];
   int ok = 1;

   pass_hr = d12p_compute_pass_create(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE, &pass);
   if (SUCCEEDED(pass_hr)) {
      res_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, in_bytes, D3D12_RESOURCE_FLAG_NONE, &in);
      if (SUCCEEDED(res_hr))
         res_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, out_bytes,
                                     D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, &out);
      if (SUCCEEDED(res_hr))
         res_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, out_bytes, D3D12_RESOURCE_FLAG_NONE, &rb);
   }
   if (SUCCEEDED(res_hr) && in != NULL) {
      D3D12_RANGE none = { 0, 0 }; /* 只写：CPU 不会读回 */
      void *p = NULL;

      map_hr = in->lpVtbl->Map(in, 0, &none, &p);
      if (SUCCEEDED(map_hr) && p != NULL) {
         memcpy(p, seed, (size_t)in_bytes);
         in->lpVtbl->Unmap(in, 0, NULL);
      } else {
         map_hr = FAILED(map_hr) ? map_hr : E_FAIL;
      }
   }
   if (SUCCEEDED(res_hr) && (in == NULL || SUCCEEDED(map_hr)) && heap == NULL) {
      heap_hr = d12p_bind_create(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 2u,
                                 D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, &heap);
      if (SUCCEEDED(heap_hr) && heap != NULL) {
         d12p_bind_starts(heap, &cpu, &gpu);
         inc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
         if (inc == 0)
            heap_hr = E_FAIL;
      }
   }
   printf("D12P-SM6 a%u test=%s shader=%s stage=setup pass_hr=0x%08lx buf_hr=0x%08lx map_hr=0x%08lx "
          "heap_hr=0x%08lx increment=%u in_bytes=%llu out_bytes=%llu\n",
          idx, test, shader, (unsigned long)pass_hr, (unsigned long)res_hr, (unsigned long)map_hr,
          (unsigned long)heap_hr, (unsigned)inc, (unsigned long long)in_bytes, (unsigned long long)out_bytes);
   if (FAILED(pass_hr)) {
      ok = 0;
      snprintf(whybuf, sizeof(whybuf), "stage=pass hr=0x%08lx", (unsigned long)pass_hr);
   } else if (FAILED(res_hr)) {
      ok = 0;
      snprintf(whybuf, sizeof(whybuf), "stage=buffers hr=0x%08lx", (unsigned long)res_hr);
   } else if (FAILED(map_hr)) {
      ok = 0;
      snprintf(whybuf, sizeof(whybuf), "stage=map_prefill hr=0x%08lx", (unsigned long)map_hr);
   } else if (FAILED(heap_hr) || heap == NULL) {
      ok = 0;
      snprintf(whybuf, sizeof(whybuf), "stage=heap hr=0x%08lx increment=%u", (unsigned long)heap_hr,
               (unsigned)inc);
   }
   if (ok) {
      d12p_sm6_srv_raw(dev, in, seed_dwords, d12p_bind_slot(cpu, 0u, inc));
      d12p_compute_uav(dev, out, NULL, DXGI_FORMAT_R32_TYPELESS, 0u, out_words, 0u, 0u,
                       d12p_bind_slot(cpu, 1u, inc));
      if (!d12p_pso_container_ok(sh)) {
         stage = "container";
         open_hr = E_FAIL;
      } else {
         d12p_pso_fill_tables(ranges, params, 2u, spans, &ver);
         stage = "serialize";
         open_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
         if (SUCCEEDED(open_hr) && rs != NULL) {
            stage = "pso";
            open_hr = d12p_pso_open_cs(dev, rs, sh, &pso);
         }
      }
      if (SUCCEEDED(open_hr) && (rs == NULL || pso == NULL))
         open_hr = E_FAIL;
      printf("D12P-SM6 a%u test=%s shader=%s stage=%s hr=0x%08lx\n", idx, test, shader, stage,
             (unsigned long)open_hr);
      if (FAILED(open_hr)) {
         ok = 0;
         snprintf(whybuf, sizeof(whybuf), "shader=%s stage=%s hr=0x%08lx", shader, stage,
                  (unsigned long)open_hr);
      }
   }
   if (ok) {
      ID3D12GraphicsCommandList *cl = pass.list;

      d12p_compute_transition(cl, out, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
      cl->lpVtbl->SetDescriptorHeaps(cl, 1, &heap);
      cl->lpVtbl->SetComputeRootSignature(cl, rs);
      cl->lpVtbl->SetPipelineState(cl, pso);
      cl->lpVtbl->SetComputeRootDescriptorTable(cl, 0, d12p_compute_gpu_slot(gpu, 0u, inc));
      cl->lpVtbl->SetComputeRootDescriptorTable(cl, 1, d12p_compute_gpu_slot(gpu, 1u, inc));
      cl->lpVtbl->Dispatch(cl, 1u, 1u, 1u);
      d12p_compute_transition(cl, out, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
      cl->lpVtbl->CopyBufferRegion(cl, rb, 0, out, 0, out_bytes);
      if (!d12p_sm6_exec(idx, test, dev, &pass, whybuf, sizeof(whybuf))) {
         ok = 0;
      } else if (!d12p_sm6_read_words(rb, got, out_words)) {
         ok = 0;
         snprintf(whybuf, sizeof(whybuf), "stage=map_read");
      } else {
         for (unsigned i = 0; i < out_words; i++) {
            if (got[i] != want(i)) {
               ok = 0;
               snprintf(whybuf, sizeof(whybuf), "index=%u got=0x%08lx want=0x%08lx", i,
                        (unsigned long)got[i], (unsigned long)want(i));
               break;
            }
         }
      }
      printf("D12P-SM6 a%u test=%s shader=%s got=0x%08lx,0x%08lx,0x%08lx,0x%08lx want=0x%08lx,0x%08lx,"
             "0x%08lx,0x%08lx\n",
             idx, test, shader, (unsigned long)got[0], out_words > 1u ? (unsigned long)got[1] : 0,
             out_words > 2u ? (unsigned long)got[2] : 0, out_words > 3u ? (unsigned long)got[3] : 0,
             (unsigned long)want(0), out_words > 1u ? (unsigned long)want(1) : 0,
             out_words > 2u ? (unsigned long)want(2) : 0, out_words > 3u ? (unsigned long)want(3) : 0);
   }
   if (!ok && why[0] == '\0')
      snprintf(why, whysz, "%s", whybuf);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   if (in != NULL)
      in->lpVtbl->Release(in);
   if (out != NULL)
      out->lpVtbl->Release(out);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   d12p_compute_pass_destroy(&pass);
   return ok;
}

/* 绑定层级 3 的一项：根签名一张 UAV 表（u0～u3）与一张 CBV 表（b0～b1），两个范围都是
 * 可变描述符；只填 UAV 0 与 CBV 0，其余堆项创建后从不写入。cs_6_0 只读写这两项，把
 * cbv0.x + 线程号写进 UAV 0 的 16 个 uint。层级低于 3 时打 SKIP：层级 2 要求表里的 CBV
 * 与 UAV 项都填充。 */
static void
d12p_sm6_bt3_unpopulated(unsigned idx, ID3D12Device *dev)
{
   static const struct d12p_pso_span spans[] = {
      { D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 4u, 0u, 0u },
      { D3D12_DESCRIPTOR_RANGE_TYPE_CBV, 2u, 0u, 0u },
   };
   static const UINT32 base = 0x100u;
   const char *test = "bt3_unpopulated";
   const struct d12p_pso_dxil *sh = d12p_sm6_find("bt3_unpopulated");
   D12P_SM6_CAPS caps;
   D12P_COMPUTE_PASS pass;
   ID3D12DescriptorHeap *heap = NULL;
   ID3D12Resource *out = NULL;
   ID3D12Resource *cb = NULL;
   ID3D12Resource *rb = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   D3D12_DESCRIPTOR_RANGE1 ranges[2];
   D3D12_ROOT_PARAMETER1 params[2];
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   D3D12_CONSTANT_BUFFER_VIEW_DESC cbvd;
   SIZE_T cpu = 0;
   UINT64 gpu = 0;
   UINT inc = 0;
   UINT32 got[16];
   const char *stage = "container";
   HRESULT pass_hr;
   HRESULT res_hr = E_FAIL;
   HRESULT map_hr = S_OK;
   HRESULT heap_hr = E_FAIL;
   HRESULT open_hr = E_FAIL;
   char why[192] = "";
   int ok = 1;

   d12p_sm6_caps(dev, &caps);
   if (FAILED(caps.opt0_hr)) {
      snprintf(why, sizeof(why), "stage=options0 hr=0x%08lx", (unsigned long)caps.opt0_hr);
      d12p_test(test, 0, why);
      return;
   }
   if (caps.binding_tier < 3u) {
      printf("TEST %-12s SKIP reason=binding_tier tier=%u\n", test, caps.binding_tier);
      return;
   }
   pass_hr = d12p_compute_pass_create(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE, &pass);
   if (SUCCEEDED(pass_hr)) {
      res_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, 16ull * 4u,
                                  D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, &out);
      if (SUCCEEDED(res_hr))
         res_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, 256u, D3D12_RESOURCE_FLAG_NONE, &cb);
      if (SUCCEEDED(res_hr))
         res_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, 16ull * 4u, D3D12_RESOURCE_FLAG_NONE, &rb);
   }
   if (SUCCEEDED(res_hr) && cb != NULL) {
      D3D12_RANGE none = { 0, 0 }; /* 只写：CPU 不会读回 */
      void *p = NULL;

      map_hr = cb->lpVtbl->Map(cb, 0, &none, &p);
      if (SUCCEEDED(map_hr) && p != NULL) {
         memset(p, 0, 256u);
         memcpy(p, &base, sizeof(base));
         cb->lpVtbl->Unmap(cb, 0, NULL);
      } else {
         map_hr = FAILED(map_hr) ? map_hr : E_FAIL;
      }
   }
   if (SUCCEEDED(res_hr) && SUCCEEDED(map_hr)) {
      heap_hr = d12p_bind_create(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 6u,
                                 D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, &heap);
      if (SUCCEEDED(heap_hr) && heap != NULL) {
         d12p_bind_starts(heap, &cpu, &gpu);
         inc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
         if (inc == 0)
            heap_hr = E_FAIL;
      }
   }
   printf("D12P-SM6 a%u test=%s shader=bt3_unpopulated stage=setup pass_hr=0x%08lx buf_hr=0x%08lx "
          "map_hr=0x%08lx heap_hr=0x%08lx increment=%u tier=%u base=0x%08lx\n",
          idx, test, (unsigned long)pass_hr, (unsigned long)res_hr, (unsigned long)map_hr,
          (unsigned long)heap_hr, (unsigned)inc, caps.binding_tier, (unsigned long)base);
   if (FAILED(pass_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=pass hr=0x%08lx", (unsigned long)pass_hr);
   } else if (FAILED(res_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=buffers hr=0x%08lx", (unsigned long)res_hr);
   } else if (FAILED(map_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=map_prefill hr=0x%08lx", (unsigned long)map_hr);
   } else if (FAILED(heap_hr) || heap == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=heap hr=0x%08lx increment=%u", (unsigned long)heap_hr, (unsigned)inc);
   }
   if (ok) {
      /* 槽 0 是 UAV 0，槽 4 是 CBV 0；槽 1～3 与 5 不写，保持未填充 */
      d12p_compute_uav(dev, out, NULL, DXGI_FORMAT_R32_TYPELESS, 0u, 16u, 0u, 0u,
                       d12p_bind_slot(cpu, 0u, inc));
      memset(&cbvd, 0, sizeof(cbvd));
      cbvd.BufferLocation = cb->lpVtbl->GetGPUVirtualAddress(cb);
      cbvd.SizeInBytes = 256u;
      dev->lpVtbl->CreateConstantBufferView(dev, &cbvd, d12p_bind_slot(cpu, 4u, inc));
      if (!d12p_pso_container_ok(sh)) {
         stage = "container";
         open_hr = E_FAIL;
      } else {
         d12p_pso_fill_tables(ranges, params, 2u, spans, &ver);
         /* 两个范围都标 DESCRIPTORS_VOLATILE。1.1 版根签名不带这个标志时描述符是静态的：
          * 根描述符表所指的描述符在设表时（录制期间）就必须已初始化，原文不分绑定层级
          * [参考: ext-src/DirectX-Specs/d3d/ResourceBinding.md:3233-3245]。层级 3 只要求
          * 着色器执行时实际访问的项有效 [参考: 同一文件:2858-2867]。规范没有写这两条怎样
          * 叠加；本项按"静态描述符的要求同样适用于层级 3"处理，让留空的项落在可变的范围
          * 里 [推断]。不标时本机 WARP 调试层对留空项报错误 646。UAV 的数据缺省就是可变，
          * CBV 的数据仍按缺省的执行期间静态。 */
         ranges[0].Flags = D3D12_DESCRIPTOR_RANGE_FLAG_DESCRIPTORS_VOLATILE;
         ranges[1].Flags = D3D12_DESCRIPTOR_RANGE_FLAG_DESCRIPTORS_VOLATILE;
         stage = "serialize";
         open_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
         if (SUCCEEDED(open_hr) && rs != NULL) {
            stage = "pso";
            open_hr = d12p_pso_open_cs(dev, rs, sh, &pso);
         }
      }
      if (SUCCEEDED(open_hr) && (rs == NULL || pso == NULL))
         open_hr = E_FAIL;
      printf("D12P-SM6 a%u test=%s shader=bt3_unpopulated stage=%s hr=0x%08lx\n", idx, test, stage,
             (unsigned long)open_hr);
      if (FAILED(open_hr)) {
         ok = 0;
         snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)open_hr);
      }
   }
   if (ok) {
      ID3D12GraphicsCommandList *cl = pass.list;

      d12p_compute_transition(cl, out, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
      cl->lpVtbl->SetDescriptorHeaps(cl, 1, &heap);
      cl->lpVtbl->SetComputeRootSignature(cl, rs);
      cl->lpVtbl->SetPipelineState(cl, pso);
      cl->lpVtbl->SetComputeRootDescriptorTable(cl, 0, d12p_compute_gpu_slot(gpu, 0u, inc));
      cl->lpVtbl->SetComputeRootDescriptorTable(cl, 1, d12p_compute_gpu_slot(gpu, 4u, inc));
      cl->lpVtbl->Dispatch(cl, 1u, 1u, 1u);
      d12p_compute_transition(cl, out, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
      cl->lpVtbl->CopyBufferRegion(cl, rb, 0, out, 0, 16ull * 4u);
      if (!d12p_sm6_exec(idx, test, dev, &pass, why, sizeof(why)) || !d12p_sm6_read_words(rb, got, 16u)) {
         ok = 0;
         if (!why[0])
            snprintf(why, sizeof(why), "stage=map_read");
      } else {
         for (unsigned i = 0; i < 16u; i++) {
            if (got[i] != base + i) {
               ok = 0;
               snprintf(why, sizeof(why), "index=%u got=0x%08lx want=0x%08lx", i, (unsigned long)got[i],
                        (unsigned long)(base + i));
               break;
            }
         }
      }
      printf("D12P-SM6 a%u test=%s tier=%u got0=0x%08lx got15=0x%08lx want0=0x%08lx want15=0x%08lx\n", idx,
             test, caps.binding_tier, (unsigned long)got[0], (unsigned long)got[15], (unsigned long)base,
             (unsigned long)(base + 15u));
   }
   d12p_test(test, ok, ok ? "" : why);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   if (out != NULL)
      out->lpVtbl->Release(out);
   if (cb != NULL)
      cb->lpVtbl->Release(cb);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   d12p_compute_pass_destroy(&pass);
}

/* 绑定层级 3 的一项：源缓冲与目的缓冲都取自 ResourceDescriptorHeap（堆项 1 是源、
 * 堆项 0 是目的），根签名带 CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED。cs_6_6 读后写，
 * 16 个 uint 的输出等于 0x1000 + 线程号。 */
static void
d12p_sm6_bt3_heap_srv_uav(unsigned idx, ID3D12Device *dev)
{
   const char *test = "bt3_heap_srv_uav";
   const unsigned nwords = 16u;
   D12P_SM6_CAPS caps;
   D12P_COMPUTE_PASS pass;
   ID3D12DescriptorHeap *heap = NULL;
   ID3D12Resource *in = NULL;
   ID3D12Resource *out = NULL;
   ID3D12Resource *rb = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   SIZE_T cpu = 0;
   UINT64 gpu = 0;
   UINT inc = 0;
   UINT32 seed[16];
   UINT32 got[16];
   const char *stage = "container";
   HRESULT pass_hr;
   HRESULT res_hr = E_FAIL;
   HRESULT map_hr = S_OK;
   HRESULT heap_hr = E_FAIL;
   HRESULT open_hr = E_FAIL;
   char why[192] = "";
   int ok = 1;

   d12p_sm6_caps(dev, &caps);
   if (FAILED(caps.opt0_hr)) {
      snprintf(why, sizeof(why), "stage=options0 hr=0x%08lx", (unsigned long)caps.opt0_hr);
      d12p_test(test, 0, why);
      return;
   }
   if (caps.binding_tier < 3u) {
      printf("TEST %-12s SKIP reason=binding_tier tier=%u\n", test, caps.binding_tier);
      return;
   }
   if (FAILED(caps.sm_hr)) {
      snprintf(why, sizeof(why), "stage=shader_model hr=0x%08lx", (unsigned long)caps.sm_hr);
      d12p_test(test, 0, why);
      return;
   }
   if (caps.sm < 0x66u) {
      d12p_sm6_skip(test, 0x66u, caps.sm);
      return;
   }
   for (unsigned i = 0; i < nwords; i++)
      seed[i] = 0x1000u + i;
   pass_hr = d12p_compute_pass_create(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE, &pass);
   if (SUCCEEDED(pass_hr)) {
      res_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, (UINT64)nwords * 4u, D3D12_RESOURCE_FLAG_NONE,
                                  &in);
      if (SUCCEEDED(res_hr))
         res_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, (UINT64)nwords * 4u,
                                     D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, &out);
      if (SUCCEEDED(res_hr))
         res_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, (UINT64)nwords * 4u, D3D12_RESOURCE_FLAG_NONE,
                                     &rb);
   }
   if (SUCCEEDED(res_hr) && in != NULL) {
      D3D12_RANGE none = { 0, 0 }; /* 只写：CPU 不会读回 */
      void *p = NULL;

      map_hr = in->lpVtbl->Map(in, 0, &none, &p);
      if (SUCCEEDED(map_hr) && p != NULL) {
         memcpy(p, seed, sizeof(seed));
         in->lpVtbl->Unmap(in, 0, NULL);
      } else {
         map_hr = FAILED(map_hr) ? map_hr : E_FAIL;
      }
   }
   if (SUCCEEDED(res_hr) && SUCCEEDED(map_hr)) {
      heap_hr = d12p_bind_create(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 2u,
                                 D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, &heap);
      if (SUCCEEDED(heap_hr) && heap != NULL) {
         d12p_bind_starts(heap, &cpu, &gpu);
         inc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
         if (inc == 0)
            heap_hr = E_FAIL;
      }
   }
   printf("D12P-SM6 a%u test=%s shader=%s stage=setup pass_hr=0x%08lx buf_hr=0x%08lx map_hr=0x%08lx "
          "heap_hr=0x%08lx increment=%u tier=%u\n",
          idx, test, test, (unsigned long)pass_hr, (unsigned long)res_hr, (unsigned long)map_hr,
          (unsigned long)heap_hr, (unsigned)inc, caps.binding_tier);
   if (FAILED(pass_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=pass hr=0x%08lx", (unsigned long)pass_hr);
   } else if (FAILED(res_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=buffers hr=0x%08lx", (unsigned long)res_hr);
   } else if (FAILED(map_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=map_prefill hr=0x%08lx", (unsigned long)map_hr);
   } else if (FAILED(heap_hr) || heap == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=heap hr=0x%08lx increment=%u", (unsigned long)heap_hr, (unsigned)inc);
   }
   if (ok) {
      /* 堆项 0 是目的 UAV，堆项 1 是源 SRV */
      d12p_compute_uav(dev, out, NULL, DXGI_FORMAT_R32_TYPELESS, 0u, nwords, 0u, 0u,
                       d12p_bind_slot(cpu, 0u, inc));
      d12p_sm6_srv_raw(dev, in, nwords, d12p_bind_slot(cpu, 1u, inc));
      open_hr = d12p_sm6_heap_open(dev, test, D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED, &rs, &pso,
                                   &stage);
      printf("D12P-SM6 a%u test=%s shader=%s stage=%s hr=0x%08lx\n", idx, test, test, stage, (unsigned long)open_hr);
      if (FAILED(open_hr)) {
         ok = 0;
         snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)open_hr);
      }
   }
   if (ok) {
      ID3D12GraphicsCommandList *cl = pass.list;

      d12p_compute_transition(cl, out, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
      cl->lpVtbl->SetDescriptorHeaps(cl, 1, &heap);
      cl->lpVtbl->SetComputeRootSignature(cl, rs);
      cl->lpVtbl->SetPipelineState(cl, pso);
      cl->lpVtbl->Dispatch(cl, 1u, 1u, 1u);
      d12p_compute_transition(cl, out, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
      cl->lpVtbl->CopyBufferRegion(cl, rb, 0, out, 0, (UINT64)nwords * 4u);
      if (!d12p_sm6_exec(idx, test, dev, &pass, why, sizeof(why)) || !d12p_sm6_read_words(rb, got, nwords)) {
         ok = 0;
         if (!why[0])
            snprintf(why, sizeof(why), "stage=map_read");
      } else {
         for (unsigned i = 0; i < nwords; i++) {
            if (got[i] != seed[i]) {
               ok = 0;
               snprintf(why, sizeof(why), "index=%u got=0x%08lx want=0x%08lx", i, (unsigned long)got[i],
                        (unsigned long)seed[i]);
               break;
            }
         }
      }
      printf("D12P-SM6 a%u test=%s tier=%u got0=0x%08lx got15=0x%08lx want0=0x%08lx want15=0x%08lx\n", idx, test,
             caps.binding_tier, (unsigned long)got[0], (unsigned long)got[15], (unsigned long)seed[0],
             (unsigned long)seed[15]);
   }
   d12p_test(test, ok, ok ? "" : why);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   if (in != NULL)
      in->lpVtbl->Release(in);
   if (out != NULL)
      out->lpVtbl->Release(out);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   d12p_compute_pass_destroy(&pass);
}

/* 2×2 的 R8G8B8A8_UNORM 纹理，四个纹素都是 (255, 0, 0, 255)，供 bt3_heap_sampler 用 */
static UINT32
d12p_sm6_bt3_red_fill(unsigned mip, unsigned x, unsigned y)
{
   (void)mip;
   (void)x;
   (void)y;
   return 0xff0000ffu; /* R=0xff、G=0、B=0、A=0xff 的位模式 */
}

/* 绑定层级 3 的一项：纹理 SRV 取自 ResourceDescriptorHeap（堆项 1），采样器取自
 * SamplerDescriptorHeap（堆项 0），目的 UAV 是 ResourceDescriptorHeap 的堆项 0；
 * 根签名带两个直接索引标志。cs_6_6 点采样取 2×2 纹理的左上纹素，读回四个 float 的位
 * 模式应为 1, 0, 0, 1。 */
static void
d12p_sm6_bt3_heap_sampler(unsigned idx, ID3D12Device *dev)
{
   static const UINT32 want[4] = { 0x3f800000u, 0x00000000u, 0x00000000u, 0x3f800000u };
   const char *test = "bt3_heap_sampler";
   D12P_SM6_CAPS caps;
   D12P_COMPUTE_PASS pass;
   D3D12_RESOURCE_DESC desc;
   D3D12_SAMPLER_DESC sd;
   ID3D12DescriptorHeap *heap = NULL;
   ID3D12DescriptorHeap *shp = NULL;
   ID3D12DescriptorHeap *heaps[2];
   ID3D12Resource *out = NULL;
   ID3D12Resource *rb = NULL;
   ID3D12Resource *tex = NULL;
   ID3D12Resource *upload = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   SIZE_T cpu = 0;
   SIZE_T shcpu = 0;
   UINT64 gpu = 0;
   UINT64 shgpu = 0;
   UINT inc = 0;
   UINT sinc = 0;
   UINT32 got[4];
   const char *stage = "container";
   HRESULT pass_hr;
   HRESULT res_hr = E_FAIL;
   HRESULT heap_hr = E_FAIL;
   HRESULT tex_hr = E_FAIL;
   HRESULT open_hr = E_FAIL;
   char why[192] = "";
   int ok = 1;

   d12p_sm6_caps(dev, &caps);
   if (FAILED(caps.opt0_hr)) {
      snprintf(why, sizeof(why), "stage=options0 hr=0x%08lx", (unsigned long)caps.opt0_hr);
      d12p_test(test, 0, why);
      return;
   }
   if (caps.binding_tier < 3u) {
      printf("TEST %-12s SKIP reason=binding_tier tier=%u\n", test, caps.binding_tier);
      return;
   }
   if (FAILED(caps.sm_hr)) {
      snprintf(why, sizeof(why), "stage=shader_model hr=0x%08lx", (unsigned long)caps.sm_hr);
      d12p_test(test, 0, why);
      return;
   }
   if (caps.sm < 0x66u) {
      d12p_sm6_skip(test, 0x66u, caps.sm);
      return;
   }
   if (!d12p_sm6_level_begin(dev, test))
      return;
   pass_hr = d12p_compute_pass_create(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE, &pass);
   if (SUCCEEDED(pass_hr)) {
      res_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, 4ull * 4u,
                                  D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, &out);
      if (SUCCEEDED(res_hr))
         res_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, 4ull * 4u, D3D12_RESOURCE_FLAG_NONE, &rb);
   }
   if (SUCCEEDED(res_hr)) {
      heap_hr = d12p_bind_create(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 2u,
                                 D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, &heap);
      if (SUCCEEDED(heap_hr))
         heap_hr = d12p_bind_create(dev, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, 1u,
                                    D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, &shp);
      if (SUCCEEDED(heap_hr) && heap != NULL && shp != NULL) {
         d12p_bind_starts(heap, &cpu, &gpu);
         d12p_bind_starts(shp, &shcpu, &shgpu);
         inc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
         sinc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
         if (inc == 0 || sinc == 0)
            heap_hr = E_FAIL;
      }
   }
   if (SUCCEEDED(res_hr) && SUCCEEDED(heap_hr)) {
      d12p_compute_uav(dev, out, NULL, DXGI_FORMAT_R32_TYPELESS, 0u, 4u, 0u, 0u,
                       d12p_bind_slot(cpu, 0u, inc));
      d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, 2u, 2u, 1u, 1u, DXGI_FORMAT_R8G8B8A8_UNORM,
                            1u, D3D12_RESOURCE_FLAG_NONE);
      tex_hr = d12p_sm6_tex_upload(dev, pass.list, &desc, d12p_sm6_bt3_red_fill, &tex, &upload);
      if (SUCCEEDED(tex_hr) && tex != NULL) {
         d12p_sm6_srv_tex2d(dev, tex, DXGI_FORMAT_R8G8B8A8_UNORM, 1u, d12p_bind_slot(cpu, 1u, inc));
         memset(&sd, 0, sizeof(sd));
         sd.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
         sd.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
         sd.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
         sd.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
         sd.MaxAnisotropy = 1;
         sd.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
         sd.MaxLOD = D3D12_FLOAT32_MAX;
         dev->lpVtbl->CreateSampler(dev, &sd, d12p_bind_slot(shcpu, 0u, sinc));
      } else {
         tex_hr = FAILED(tex_hr) ? tex_hr : E_FAIL;
      }
   }
   printf("D12P-SM6 a%u test=%s shader=%s stage=setup pass_hr=0x%08lx buf_hr=0x%08lx heap_hr=0x%08lx "
          "tex_hr=0x%08lx increment=%u sampler_increment=%u tier=%u\n",
          idx, test, test, (unsigned long)pass_hr, (unsigned long)res_hr, (unsigned long)heap_hr,
          (unsigned long)tex_hr, (unsigned)inc, (unsigned)sinc, caps.binding_tier);
   if (FAILED(pass_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=pass hr=0x%08lx", (unsigned long)pass_hr);
   } else if (FAILED(res_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=buffers hr=0x%08lx", (unsigned long)res_hr);
   } else if (FAILED(heap_hr) || heap == NULL || shp == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=heap hr=0x%08lx increment=%u", (unsigned long)heap_hr, (unsigned)inc);
   } else if (FAILED(tex_hr) || tex == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=texture hr=0x%08lx", (unsigned long)tex_hr);
   }
   if (ok) {
      open_hr = d12p_sm6_heap_open(dev, test,
                                   (D3D12_ROOT_SIGNATURE_FLAGS)(
                                       D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED |
                                       D3D12_ROOT_SIGNATURE_FLAG_SAMPLER_HEAP_DIRECTLY_INDEXED),
                                   &rs, &pso, &stage);
      printf("D12P-SM6 a%u test=%s shader=%s stage=%s hr=0x%08lx\n", idx, test, test, stage, (unsigned long)open_hr);
      if (FAILED(open_hr)) {
         ok = 0;
         snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)open_hr);
      }
   }
   if (ok) {
      ID3D12GraphicsCommandList *cl = pass.list;

      heaps[0] = heap;
      heaps[1] = shp;
      d12p_compute_transition(cl, out, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
      cl->lpVtbl->SetDescriptorHeaps(cl, 2, heaps);
      cl->lpVtbl->SetComputeRootSignature(cl, rs);
      cl->lpVtbl->SetPipelineState(cl, pso);
      cl->lpVtbl->Dispatch(cl, 1u, 1u, 1u);
      d12p_compute_transition(cl, out, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
      cl->lpVtbl->CopyBufferRegion(cl, rb, 0, out, 0, 4ull * 4u);
      if (!d12p_sm6_exec(idx, test, dev, &pass, why, sizeof(why)) || !d12p_sm6_read_words(rb, got, 4u)) {
         ok = 0;
         if (!why[0])
            snprintf(why, sizeof(why), "stage=map_read");
      } else {
         for (unsigned i = 0; i < 4u; i++) {
            if (got[i] != want[i]) {
               ok = 0;
               snprintf(why, sizeof(why), "index=%u got=0x%08lx want=0x%08lx", i, (unsigned long)got[i],
                        (unsigned long)want[i]);
               break;
            }
         }
      }
      printf("D12P-SM6 a%u test=%s tier=%u got=0x%08lx,0x%08lx,0x%08lx,0x%08lx want=0x%08lx,0x%08lx,0x%08lx,"
             "0x%08lx\n",
             idx, test, caps.binding_tier, (unsigned long)got[0], (unsigned long)got[1], (unsigned long)got[2],
             (unsigned long)got[3], (unsigned long)want[0], (unsigned long)want[1], (unsigned long)want[2],
             (unsigned long)want[3]);
   }
   d12p_test(test, ok, ok ? "" : why);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (shp != NULL)
      shp->lpVtbl->Release(shp);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   if (upload != NULL)
      upload->lpVtbl->Release(upload);
   if (tex != NULL)
      tex->lpVtbl->Release(tex);
   if (out != NULL)
      out->lpVtbl->Release(out);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   d12p_compute_pass_destroy(&pass);
}

/* sm69_isspecial_f16 的期望：十二个 16 位输入的 isnan/isinf/isfinite/isnormal 四位，
 * 多出的四个线程读 +0，结果只有 isfinite。 */
static UINT32
d12p_sm6_want_isspecial_f16(UINT64 i)
{
   static const UINT32 table[12] = { 0x4u, 0x4u, 0x4u, 0x4u, 0xcu, 0xcu, 0xcu, 0xcu,
                                     0x2u, 0x2u, 0x1u, 0x1u };

   return i < 12u ? table[i] : 0x4u;
}

/* 6.9 的一项：十六个 16 位输入（零、非规格化数、规格化数、无穷与两种 NaN）经
 * isnan、isinf、isfinite、isnormal 各写一位。输入与期望见下面的 halves 表与 want 函数。 */
static void
d12p_sm6_sm69_isspecial_f16(unsigned idx, ID3D12Device *dev)
{
   static const UINT32 halves[16] = { 0x0000u, 0x8000u, 0x0001u, 0x03ffu, 0x0400u, 0x3c00u,
                                      0xbc00u, 0x7bffu, 0x7c00u, 0xfc00u, 0x7e00u, 0x7c01u,
                                      0x0000u, 0x0000u, 0x0000u, 0x0000u };
   const char *test = "sm69_isspecial_f16";
   D12P_SM6_CAPS caps;
   UINT32 seed[8];
   char why[192] = "";

   d12p_sm6_caps(dev, &caps);
   if (FAILED(caps.sm_hr)) {
      snprintf(why, sizeof(why), "stage=shader_model hr=0x%08lx", (unsigned long)caps.sm_hr);
      d12p_test(test, 0, why);
      return;
   }
   if (caps.sm < 0x69u) {
      d12p_sm6_skip(test, 0x69u, caps.sm);
      return;
   }
   for (unsigned i = 0; i < 8u; i++)
      seed[i] = halves[2u * i] | (halves[2u * i + 1u] << 16u);
   d12p_test(test,
             d12p_sm6_in_out(idx, dev, test, test, seed, 8u, 16u, d12p_sm6_want_isspecial_f16, why, sizeof(why)),
             why);
}

/* sm69_long_vector8 的期望：输入的第 k 个元素是 k*0.5-1，乘 2 加 1 之后是 k-1，
 * 十六个元素都是精确的整数。 */
static UINT32
d12p_sm6_want_long8(UINT64 i)
{
   return d12p_sm6_f32_bits((float)i - 1.0f);
}

/* 6.9 的一项：两个线程各取一个八分量向量，逐元素乘 2 加 1 后写回。 */
static void
d12p_sm6_sm69_long_vector8(unsigned idx, ID3D12Device *dev)
{
   const char *test = "sm69_long_vector8";
   D12P_SM6_CAPS caps;
   UINT32 seed[16];
   char why[192] = "";

   d12p_sm6_caps(dev, &caps);
   if (FAILED(caps.sm_hr)) {
      snprintf(why, sizeof(why), "stage=shader_model hr=0x%08lx", (unsigned long)caps.sm_hr);
      d12p_test(test, 0, why);
      return;
   }
   if (caps.sm < 0x69u) {
      d12p_sm6_skip(test, 0x69u, caps.sm);
      return;
   }
   for (unsigned i = 0; i < 16u; i++)
      seed[i] = d12p_sm6_f32_bits(0.5f * (float)i - 1.0f);
   d12p_test(test,
             d12p_sm6_in_out(idx, dev, test, test, seed, 16u, 16u, d12p_sm6_want_long8, why, sizeof(why)), why);
}

/*
 * ---- 类型化资源上的 64 位原子（sm66_typed_i64_*）-------------------------------
 * 三项的目标都是 16 个 64 位值：sm66_typed_i64_tex 与 sm66_typed_i64_cmpxchg 用 4x4 的
 * R32G32_UINT 二维纹理，sm66_typed_i64_buf 用 16 个元素的缓冲、R32G32_UINT 的类型化 UAV。
 * D3D12 规定类型化资源上的 64 位原子只用 R32G32_UINT 格式，着色器里声明为 uint64_t
 * [参考: ext-src/DirectX-Specs/d3d/HLSL_SM_6_6_Int64_and_Float_Atomics.md:125-127]。
 * 档位要 6.6，另要 OPTIONS9 的 AtomicInt64OnTypedResourceSupported 为真，为假时打
 * SKIP reason=cap field=AtomicInt64OnTypedResourceSupported value=0。
 *
 * 初值 v0[i] = (i << 32) | 0xFFFFFFF0，经上传缓冲拷进目标。前两项派发 4 组 16 个线程，
 * 线程 t = 0..63 对下标 i = t % 16（纹理坐标 (i % 4, i / 4)）按 i / 4 选运算：0 行加
 * 0x0000000100000001 * (t + 1)，1 行取 (t << 40) | t 的最大值，2 行或 1 << t，3 行异或
 * t * 0x9E3779B97F4A7C15（按 2^64 回绕）。四种运算可交换，终值与线程的执行次序无关；
 * 0 行的初值低 32 位是 0xFFFFFFF0，加法向高 32 位进位，两路 32 位的加法得不出这个终值。
 * sm66_typed_i64_cmpxchg 派发 1 组 16 个线程，线程 t 对纹素 t 比较交换：偶数线程的比较值
 * 是 v0[t]（交换成功），奇数线程是 v0[t] + 1（交换失败），交换值 0xC0DE000000000000 | t；
 * 返回的原值写进 u1 的原始缓冲（第 t 个 64 位，低 32 位在前）。
 *
 * 下面三张期望表是按上述规则用 64 位整数计算得到的终值，表中逐个写出计算结果：
 * 纹理与缓冲两项的运算相同，共用一张表。
 */
#define D12P_SM66_TI64_N 16u    /* 目标的 64 位值个数 */
#define D12P_SM66_TI64_SIDE 4u  /* 纹理的边长 */

static const UINT64 d12p_sm66_ti64_want_ops[D12P_SM66_TI64_N] = {
   0x0000006500000054ull, 0x0000006A00000058ull, 0x0000006F0000005Cull, 0x0000007400000060ull,
   0x0000340000000034ull, 0x0000350000000035ull, 0x0000360000000036ull, 0x0000370000000037ull,
   0x01000108FFFFFFF0ull, 0x02000209FFFFFFF0ull, 0x0400040AFFFFFFF0ull, 0x0800080BFFFFFFF0ull,
   0x0000886CD11FFA30ull, 0x986180CDD6EFE230ull, 0x11104E2EE83FFA70ull, 0x8E7E310FED5FF2B0ull,
};

/* sm66_typed_i64_cmpxchg 的纹素终值 */
static const UINT64 d12p_sm66_ti64_want_cx_texel[D12P_SM66_TI64_N] = {
   0xC0DE000000000000ull, 0x00000001FFFFFFF0ull, 0xC0DE000000000002ull, 0x00000003FFFFFFF0ull,
   0xC0DE000000000004ull, 0x00000005FFFFFFF0ull, 0xC0DE000000000006ull, 0x00000007FFFFFFF0ull,
   0xC0DE000000000008ull, 0x00000009FFFFFFF0ull, 0xC0DE00000000000Aull, 0x0000000BFFFFFFF0ull,
   0xC0DE00000000000Cull, 0x0000000DFFFFFFF0ull, 0xC0DE00000000000Eull, 0x0000000FFFFFFFF0ull,
};

/* sm66_typed_i64_cmpxchg 每个线程取得的原值 */
static const UINT64 d12p_sm66_ti64_want_cx_ret[D12P_SM66_TI64_N] = {
   0x00000000FFFFFFF0ull, 0x00000001FFFFFFF0ull, 0x00000002FFFFFFF0ull, 0x00000003FFFFFFF0ull,
   0x00000004FFFFFFF0ull, 0x00000005FFFFFFF0ull, 0x00000006FFFFFFF0ull, 0x00000007FFFFFFF0ull,
   0x00000008FFFFFFF0ull, 0x00000009FFFFFFF0ull, 0x0000000AFFFFFFF0ull, 0x0000000BFFFFFFF0ull,
   0x0000000CFFFFFFF0ull, 0x0000000DFFFFFFF0ull, 0x0000000EFFFFFFF0ull, 0x0000000FFFFFFFF0ull,
};

/* 下标 i 处的初值 */
static UINT64
d12p_sm66_ti64_v0(unsigned i)
{
   return ((UINT64)i << 32) | 0xFFFFFFF0ull;
}

/* 在 n 个 64 位值里找第一处不符：返回其下标，全部相符时返回 n */
static unsigned
d12p_sm66_ti64_first_diff(const UINT64 *got, const UINT64 *want, unsigned n)
{
   for (unsigned i = 0; i < n; i++)
      if (got[i] != want[i])
         return i;
   return n;
}

/*
 * 一项的全部流程。is_buffer 为 0 时目标是纹理，为 1 时是缓冲；groups 是 X 方向的组数；
 * want_ret 非空时（比较交换）另比对 u1 里的 16 个原值。
 * 根签名是两张单范围表：u0 是目标的类型化 UAV，u1 是原值缓冲的原始 UAV。不用 u1 的
 * 两份着色器也照样绑这张表，三项共用一份根签名的形状。
 */
static void
d12p_sm66_typed_i64(unsigned idx, ID3D12Device *dev, const char *test, const char *shader, int is_buffer,
                    unsigned groups, const UINT64 *want, const UINT64 *want_ret)
{
   static const struct d12p_pso_span spans[] = {
      { D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1u, 0u, 0u },
      { D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1u, 1u, 0u },
   };
   const UINT64 ret_bytes = (UINT64)D12P_SM66_TI64_N * 8u;
   const struct d12p_pso_dxil *sh = d12p_sm6_find(shader);
   D3D12_DESCRIPTOR_RANGE1 ranges[2];
   D3D12_ROOT_PARAMETER1 params[2];
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   D3D12_RESOURCE_DESC desc;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp;
   D12P_COMPUTE_PASS pass;
   ID3D12Resource *target = NULL;
   ID3D12Resource *up = NULL;
   ID3D12Resource *rb = NULL;
   ID3D12Resource *ret = NULL;
   ID3D12Resource *ret_rb = NULL;
   ID3D12DescriptorHeap *heap = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   SIZE_T cpu = 0;
   UINT64 gpu = 0;
   UINT inc = 0;
   UINT64 total = 0;
   UINT64 got[D12P_SM66_TI64_N];
   UINT64 got_ret[D12P_SM66_TI64_N];
   const char *stage = "pass";
   char why[192] = "";
   unsigned bad = D12P_SM66_TI64_N;
   unsigned bad_ret = D12P_SM66_TI64_N;
   HRESULT hr;
   int ok = 1;

   memset(got, 0, sizeof(got));
   memset(got_ret, 0, sizeof(got_ret));
   memset(&fp, 0, sizeof(fp));
   memset(&pass, 0, sizeof(pass));
   if (!d12p_sm6_begin(dev, test, 0x66u, "AtomicInt64OnTypedResourceSupported"))
      return;

   hr = d12p_compute_pass_create(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE, &pass);
   if (SUCCEEDED(hr) && pass.list == NULL)
      hr = E_FAIL;
   /* 目标与它的布局：纹理按 GetCopyableFootprints 的行距上传与读回，缓冲是紧排的 16 个值 */
   if (SUCCEEDED(hr)) {
      stage = "target";
      if (is_buffer) {
         total = ret_bytes;
         hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, total, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                                 &target);
      } else {
         UINT rows = 0;
         UINT64 row_bytes = 0;

         d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, D12P_SM66_TI64_SIDE, D12P_SM66_TI64_SIDE,
                               1, 1, DXGI_FORMAT_R32G32_UINT, 1, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
         hr = d12p_tex_committed(dev, &desc, &target);
         if (SUCCEEDED(hr)) {
            dev->lpVtbl->GetCopyableFootprints(dev, &desc, 0, 1, 0, &fp, &rows, &row_bytes, &total);
            if (total == 0u || rows != D12P_SM66_TI64_SIDE || fp.Footprint.RowPitch < D12P_SM66_TI64_SIDE * 8u)
               hr = E_FAIL;
         }
      }
      if (SUCCEEDED(hr) && target == NULL)
         hr = E_FAIL;
   }
   if (SUCCEEDED(hr)) {
      stage = "buffers";
      hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, total, D3D12_RESOURCE_FLAG_NONE, &up);
      if (SUCCEEDED(hr))
         hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, total, D3D12_RESOURCE_FLAG_NONE, &rb);
      if (SUCCEEDED(hr))
         hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, ret_bytes, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                                 &ret);
      if (SUCCEEDED(hr))
         hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, ret_bytes, D3D12_RESOURCE_FLAG_NONE, &ret_rb);
      if (SUCCEEDED(hr) && (up == NULL || rb == NULL || ret == NULL || ret_rb == NULL))
         hr = E_FAIL;
   }
   /* 初值写进上传缓冲：纹理第 y 行从 fp.Offset + y * RowPitch 起，每个纹素 8 字节 */
   if (SUCCEEDED(hr)) {
      D3D12_RANGE written;
      void *p = NULL;

      stage = "map_upload";
      written.Begin = 0;
      written.End = (SIZE_T)total;
      hr = up->lpVtbl->Map(up, 0, &written, &p);
      if (SUCCEEDED(hr) && p == NULL)
         hr = E_FAIL;
      if (SUCCEEDED(hr)) {
         memset(p, 0, (size_t)total);
         for (unsigned i = 0; i < D12P_SM66_TI64_N; i++) {
            const UINT64 v = d12p_sm66_ti64_v0(i);
            size_t off = (size_t)i * 8u;

            if (!is_buffer)
               off = (size_t)fp.Offset + (size_t)(i / D12P_SM66_TI64_SIDE) * fp.Footprint.RowPitch +
                     (size_t)(i % D12P_SM66_TI64_SIDE) * 8u;
            memcpy((unsigned char *)p + off, &v, 8u);
         }
         up->lpVtbl->Unmap(up, 0, NULL);
      }
   }
   if (SUCCEEDED(hr)) {
      stage = "heap";
      hr = d12p_bind_create(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 2u, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE,
                            &heap);
      if (SUCCEEDED(hr) && heap == NULL)
         hr = E_FAIL;
      if (SUCCEEDED(hr)) {
         d12p_bind_starts(heap, &cpu, &gpu);
         inc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
         if (inc == 0u)
            hr = E_FAIL;
      }
   }
   if (SUCCEEDED(hr)) {
      HRESULT removed;

      stage = "view";
      if (is_buffer) {
         d12p_compute_uav(dev, target, NULL, DXGI_FORMAT_R32G32_UINT, 0u, D12P_SM66_TI64_N, 0u, 0u,
                          d12p_bind_slot(cpu, 0u, inc));
      } else {
         D3D12_UNORDERED_ACCESS_VIEW_DESC uav;

         memset(&uav, 0, sizeof(uav));
         uav.Format = DXGI_FORMAT_R32G32_UINT;
         uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
         uav.Texture2D.MipSlice = 0;
         uav.Texture2D.PlaneSlice = 0;
         dev->lpVtbl->CreateUnorderedAccessView(dev, target, NULL, &uav, d12p_bind_slot(cpu, 0u, inc));
      }
      d12p_compute_uav(dev, ret, NULL, DXGI_FORMAT_R32_TYPELESS, 0u, (unsigned)(ret_bytes / 4u), 0u, 0u,
                       d12p_bind_slot(cpu, 1u, inc));
      /* 建视图没有返回值：建完之后设备被移除就是视图被拒 */
      removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
      if (removed != S_OK)
         hr = removed;
   }
   if (SUCCEEDED(hr)) {
      stage = "container";
      if (!d12p_pso_container_ok(sh)) {
         hr = E_FAIL;
      } else {
         d12p_pso_fill_tables(ranges, params, 2u, spans, &ver);
         stage = "serialize";
         hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
         if (SUCCEEDED(hr) && rs != NULL) {
            stage = "pso";
            hr = d12p_pso_open_cs(dev, rs, sh, &pso);
         }
         if (SUCCEEDED(hr) && (rs == NULL || pso == NULL))
            hr = E_FAIL;
      }
   }
   if (SUCCEEDED(hr)) {
      ID3D12GraphicsCommandList *cl = pass.list;

      if (is_buffer) {
         cl->lpVtbl->CopyBufferRegion(cl, target, 0, up, 0, total);
      } else {
         D3D12_TEXTURE_COPY_LOCATION src, dst;

         d12p_compute_transition(cl, target, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
         memset(&src, 0, sizeof(src));
         src.pResource = up;
         src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
         src.PlacedFootprint = fp;
         memset(&dst, 0, sizeof(dst));
         dst.pResource = target;
         dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
         dst.SubresourceIndex = 0;
         cl->lpVtbl->CopyTextureRegion(cl, &dst, 0, 0, 0, &src, NULL);
      }
      d12p_compute_transition(cl, target, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
      d12p_compute_transition(cl, ret, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
      cl->lpVtbl->SetDescriptorHeaps(cl, 1, &heap);
      cl->lpVtbl->SetComputeRootSignature(cl, rs);
      cl->lpVtbl->SetPipelineState(cl, pso);
      cl->lpVtbl->SetComputeRootDescriptorTable(cl, 0, d12p_compute_gpu_slot(gpu, 0u, inc));
      cl->lpVtbl->SetComputeRootDescriptorTable(cl, 1, d12p_compute_gpu_slot(gpu, 1u, inc));
      cl->lpVtbl->Dispatch(cl, groups, 1u, 1u);
      d12p_compute_transition(cl, target, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
      d12p_compute_transition(cl, ret, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
      if (is_buffer) {
         cl->lpVtbl->CopyBufferRegion(cl, rb, 0, target, 0, total);
      } else {
         D3D12_TEXTURE_COPY_LOCATION src, dst;

         memset(&src, 0, sizeof(src));
         src.pResource = target;
         src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
         src.SubresourceIndex = 0;
         memset(&dst, 0, sizeof(dst));
         dst.pResource = rb;
         dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
         dst.PlacedFootprint = fp;
         cl->lpVtbl->CopyTextureRegion(cl, &dst, 0, 0, 0, &src, NULL);
      }
      cl->lpVtbl->CopyBufferRegion(cl, ret_rb, 0, ret, 0, ret_bytes);
      stage = "run";
      if (!d12p_sm6_exec(idx, test, dev, &pass, why, sizeof(why)))
         ok = 0;
      if (ok) {
         D3D12_RANGE all;
         D3D12_RANGE none = { 0, 0 }; /* 只读：没有写回 */
         void *p = NULL;

         all.Begin = 0;
         all.End = (SIZE_T)total;
         hr = rb->lpVtbl->Map(rb, 0, &all, &p);
         if (SUCCEEDED(hr) && p != NULL) {
            for (unsigned i = 0; i < D12P_SM66_TI64_N; i++) {
               size_t off = (size_t)i * 8u;

               if (!is_buffer)
                  off = (size_t)fp.Offset + (size_t)(i / D12P_SM66_TI64_SIDE) * fp.Footprint.RowPitch +
                        (size_t)(i % D12P_SM66_TI64_SIDE) * 8u;
               memcpy(&got[i], (const unsigned char *)p + off, 8u);
            }
            rb->lpVtbl->Unmap(rb, 0, &none);
         } else {
            ok = 0;
            snprintf(why, sizeof(why), "stage=map_readback hr=0x%08lx", (unsigned long)(FAILED(hr) ? hr : E_FAIL));
         }
      }
      if (ok && want_ret != NULL) {
         UINT32 words[D12P_SM66_TI64_N * 2u];

         if (!d12p_sm6_read_words(ret_rb, words, D12P_SM66_TI64_N * 2u)) {
            ok = 0;
            snprintf(why, sizeof(why), "stage=map_returned");
         } else {
            for (unsigned i = 0; i < D12P_SM66_TI64_N; i++)
               got_ret[i] = (UINT64)words[2u * i] | ((UINT64)words[2u * i + 1u] << 32);
         }
      }
   } else {
      ok = 0;
      snprintf(why, sizeof(why), "shader=%s stage=%s hr=0x%08lx", shader, stage, (unsigned long)hr);
   }

   if (ok) {
      bad = d12p_sm66_ti64_first_diff(got, want, D12P_SM66_TI64_N);
      if (want_ret != NULL)
         bad_ret = d12p_sm66_ti64_first_diff(got_ret, want_ret, D12P_SM66_TI64_N);
      printf("D12P-SM6 a%u test=%s target=%s groups=%u row_pitch=%u got0=0x%016llx got15=0x%016llx first_diff=%u"
             " ret0=0x%016llx ret15=0x%016llx first_ret_diff=%u\n",
             idx, test, is_buffer ? "buffer" : "texture2d", groups, (unsigned)fp.Footprint.RowPitch,
             (unsigned long long)got[0], (unsigned long long)got[D12P_SM66_TI64_N - 1u], bad,
             (unsigned long long)got_ret[0], (unsigned long long)got_ret[D12P_SM66_TI64_N - 1u], bad_ret);
      if (bad < D12P_SM66_TI64_N) {
         ok = 0;
         if (is_buffer)
            snprintf(why, sizeof(why), "field=value index=%u got=0x%016llx want=0x%016llx", bad,
                     (unsigned long long)got[bad], (unsigned long long)want[bad]);
         else
            snprintf(why, sizeof(why), "field=value index=%u texel=(%u,%u) got=0x%016llx want=0x%016llx", bad,
                     bad % D12P_SM66_TI64_SIDE, bad / D12P_SM66_TI64_SIDE, (unsigned long long)got[bad],
                     (unsigned long long)want[bad]);
      } else if (bad_ret < D12P_SM66_TI64_N) {
         ok = 0;
         snprintf(why, sizeof(why), "field=returned index=%u got=0x%016llx want=0x%016llx", bad_ret,
                  (unsigned long long)got_ret[bad_ret], (unsigned long long)want_ret[bad_ret]);
      }
   }
   d12p_test(test, ok, ok ? "" : why);

   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   if (ret_rb != NULL)
      ret_rb->lpVtbl->Release(ret_rb);
   if (ret != NULL)
      ret->lpVtbl->Release(ret);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (up != NULL)
      up->lpVtbl->Release(up);
   if (target != NULL)
      target->lpVtbl->Release(target);
   d12p_compute_pass_destroy(&pass);
}

static void
d12p_sm66_typed_i64_tex(unsigned idx, ID3D12Device *dev)
{
   d12p_sm66_typed_i64(idx, dev, "sm66_typed_i64_tex", "sm66_typed_i64_tex", 0, 4u, d12p_sm66_ti64_want_ops, NULL);
}

static void
d12p_sm66_typed_i64_buf(unsigned idx, ID3D12Device *dev)
{
   d12p_sm66_typed_i64(idx, dev, "sm66_typed_i64_buf", "sm66_typed_i64_buf", 1, 4u, d12p_sm66_ti64_want_ops, NULL);
}

static void
d12p_sm66_typed_i64_cmpxchg(unsigned idx, ID3D12Device *dev)
{
   d12p_sm66_typed_i64(idx, dev, "sm66_typed_i64_cmpxchg", "sm66_typed_i64_cmpxchg", 0, 1u,
                       d12p_sm66_ti64_want_cx_texel, d12p_sm66_ti64_want_cx_ret);
}

/*
 * ---- 各图形阶段的波操作（sm60_wave_*）-------------------------------------------
 * 三项分别在顶点、域、几何着色器里算四个波操作：c = WaveActiveCountBits(true)、
 * p = WavePrefixCountBits(true)、f = WaveReadLaneFirst(v)、s = WaveActiveSum(v)，v 是本项的
 * 调用号。每个调用画一个点，落在 4x4 渲染目标的像素 (v % 4, v / 4)，即像素下标等于 v。
 * 四个值写进三处：
 *   - 位置：着色器按位打包后放进 SV_Position.z，像素着色器解出写进渲染目标 1 的 x；
 *   - varying：像素着色器把 nointerpolation 的四个值写进渲染目标 0，调用号写进渲染目标 1 的 y；
 *   - UAV：着色器写进根 UAV 原始缓冲的第 v 项（16 字节）。
 * 硬件把一个着色器拆成算位置与算 varying 两段分别执行、或者多执行不存在的调用时，三处的值
 * 会不同。判据与一个波里有哪些调用无关，不写固定数值：
 *   1. 每个 v 的三处相同，渲染目标 1 的 y 等于 v；没有调用的像素保持清除值 0。
 *   2. 按 f 分组（f 是波内某个调用的 v，同一个波的 f 相同）：1 <= c <= min(调用数, WaveLaneCountMax)；
 *      组内各调用的 c 都等于组的大小；组内的 p 恰好是 0..c-1 各一次；s 等于组内 v 之和；
 *      p 为 0 的调用的 v 等于 f。最后一条的依据：WaveReadLaneFirst 取下标最小的活动通道的值，
 *      WavePrefixCountBits 在下标最小的活动通道上为 0（DirectXShaderCompiler.wiki 的
 *      Wave-Intrinsics.md）；两者指同一个通道。通道下标与 v 的大小次序无关，因此不要求 f 是组内最小的 v。
 * 打包的位宽见 hlsl\sm60_wave_vs.hlsl：c 5 位、p 与 f 各 4 位、s 7 位，z = 打包值 / 2^20。
 */
#define D12P_SM60_MIN 0x60u
/* 渲染目标的像素数，也是一项调用数的上限与 UAV 的项数 */
#define D12P_SM60_WAVE_PIXELS (D12P_SM67_RT_SIZE * D12P_SM67_RT_SIZE)

typedef struct D12P_SM60_WAVE_ITEM {
   const char *test;
   const char *vs;
   const char *hs; /* 为空时没有外壳与域两段 */
   const char *ds;
   const char *gs; /* 为空时没有几何段 */
   D3D12_PRIMITIVE_TOPOLOGY_TYPE topo_type;
   D3D_PRIMITIVE_TOPOLOGY topo;
   UINT draw_vertices; /* DrawInstanced 的顶点数 */
   unsigned calls;     /* 波操作所在阶段的调用数，也是画出的点数 */
} D12P_SM60_WAVE_ITEM;

/* 顶点 16 个点；域 5 个一控制点补丁、每个补丁 3 个域点；几何 16 个输入点、每个发出 1 个点 */
static const D12P_SM60_WAVE_ITEM d12p_sm60_wave_items[3] = {
   { "sm60_wave_vs", "sm60_wave_vs", NULL, NULL, NULL, D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT,
     D3D_PRIMITIVE_TOPOLOGY_POINTLIST, 16u, 16u },
   { "sm60_wave_ds", "sm60_wave_feed_vs", "sm60_wave_hs", "sm60_wave_ds", NULL, D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH,
     D3D_PRIMITIVE_TOPOLOGY_1_CONTROL_POINT_PATCHLIST, 5u, 15u },
   { "sm60_wave_gs", "sm60_wave_feed_vs", NULL, NULL, "sm60_wave_gs", D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT,
     D3D_PRIMITIVE_TOPOLOGY_POINTLIST, 16u, 16u },
};

/* 与着色器相同的打包 */
static UINT32
d12p_sm60_wave_pack(const UINT32 *w)
{
   return (w[0] & 31u) | ((w[1] & 15u) << 5) | ((w[2] & 15u) << 9) | ((w[3] & 127u) << 13);
}

/*
 * 按本节开头的判据比对。var 是渲染目标 0（每像素四个值），pos 是渲染目标 1（x 是位置一段的
 * 打包值，y 是调用号），uav 是 UAV 的 16 项。不符时把第一处写进 why，返回 0。
 */
static int
d12p_sm60_wave_judge(unsigned calls, unsigned lanes_max, const UINT32 *var, const UINT32 *pos, const UINT32 *uav,
                     char *why, size_t why_sz)
{
   const unsigned cmax = (lanes_max != 0u && lanes_max < calls) ? lanes_max : calls;

   for (unsigned v = 0; v < D12P_SM60_WAVE_PIXELS; v++) {
      const UINT32 *w = &var[v * 4u];
      const UINT32 *q = &pos[v * 4u];
      const UINT32 *u = &uav[v * 4u];

      if (v >= calls) {
         if (w[0] | w[1] | w[2] | w[3] | q[0] | q[1] | q[2] | q[3]) {
            snprintf(why, why_sz, "check=undrawn v=%u c=%lu p=%lu f=%lu s=%lu", v, (unsigned long)w[0],
                     (unsigned long)w[1], (unsigned long)w[2], (unsigned long)w[3]);
            return 0;
         }
         continue;
      }
      if (q[1] != v) {
         snprintf(why, why_sz, "check=vid v=%u got=%lu c=%lu p=%lu f=%lu s=%lu", v, (unsigned long)q[1],
                  (unsigned long)w[0], (unsigned long)w[1], (unsigned long)w[2], (unsigned long)w[3]);
         return 0;
      }
      if (memcmp(w, u, 4u * sizeof(UINT32)) != 0) {
         snprintf(why, why_sz, "check=uav v=%u c=%lu p=%lu f=%lu s=%lu uav=(%lu,%lu,%lu,%lu)", v,
                  (unsigned long)w[0], (unsigned long)w[1], (unsigned long)w[2], (unsigned long)w[3],
                  (unsigned long)u[0], (unsigned long)u[1], (unsigned long)u[2], (unsigned long)u[3]);
         return 0;
      }
      if (d12p_sm60_wave_pack(w) != q[0]) {
         snprintf(why, why_sz, "check=position v=%u c=%lu p=%lu f=%lu s=%lu pack=0x%05lx position=0x%05lx", v,
                  (unsigned long)w[0], (unsigned long)w[1], (unsigned long)w[2], (unsigned long)w[3],
                  (unsigned long)d12p_sm60_wave_pack(w), (unsigned long)q[0]);
         return 0;
      }
   }
   for (unsigned v = 0; v < calls; v++) {
      const UINT32 *w = &var[v * 4u];
      unsigned size = 0, leaders = 0, leader = 0;
      UINT32 sum = 0, pmask = 0;
      int same_c = 1;
      const char *check = NULL;

      for (unsigned m = 0; m < calls; m++) {
         const UINT32 *o = &var[m * 4u];

         if (o[2] != w[2])
            continue;
         size++;
         sum += m;
         same_c = same_c && o[0] == w[0];
         if (o[1] < 32u)
            pmask |= 1u << o[1];
         if (o[1] == 0u) {
            leaders++;
            leader = m;
         }
      }
      if (w[0] < 1u || w[0] > cmax)
         check = "count_range";
      else if (!same_c || size != w[0])
         check = "count_vs_group";
      else if (pmask != ((1u << w[0]) - 1u))
         check = "prefix";
      else if (sum != w[3])
         check = "sum";
      else if (leaders != 1u || leader != w[2])
         check = "first";
      if (check != NULL) {
         snprintf(why, why_sz, "check=%s v=%u c=%lu p=%lu f=%lu s=%lu group=%u group_sum=%lu cmax=%u", check, v,
                  (unsigned long)w[0], (unsigned long)w[1], (unsigned long)w[2], (unsigned long)w[3], size,
                  (unsigned long)sum, cmax);
         return 0;
      }
   }
   return 1;
}

/* 波操作三项的管线状态：两个 R32G32B32A32_UINT 渲染目标、不绑深度模板视图、单样本、
 * 不剔除、深度测试关闭（理由同 d12p_sm67_gfx_pso），外壳、域、几何三段按项给出。 */
static HRESULT
d12p_sm60_wave_pso(ID3D12Device *dev, ID3D12RootSignature *rs, const D12P_SM60_WAVE_ITEM *it,
                   const struct d12p_pso_dxil *const sh[5], ID3D12PipelineState **pso)
{
   D3D12_GRAPHICS_PIPELINE_STATE_DESC desc;
   D3D12_SHADER_BYTECODE *slot[5];

   *pso = NULL;
   memset(&desc, 0, sizeof(desc));
   slot[0] = &desc.VS;
   slot[1] = &desc.HS;
   slot[2] = &desc.DS;
   slot[3] = &desc.GS;
   slot[4] = &desc.PS;
   for (unsigned i = 0; i < 5u; i++) {
      if (sh[i] != NULL) {
         slot[i]->pShaderBytecode = sh[i]->bytes;
         slot[i]->BytecodeLength = sh[i]->size;
      }
   }
   desc.pRootSignature = rs;
   d12p_gfx_default_blend(&desc.BlendState);
   memset(&desc.RasterizerState, 0, sizeof(desc.RasterizerState));
   desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
   desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
   desc.RasterizerState.DepthClipEnable = TRUE;
   d12p_gfx_default_depth_stencil(&desc.DepthStencilState);
   desc.DepthStencilState.DepthEnable = FALSE;
   desc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
   desc.SampleMask = 0xffffffffu;
   desc.IBStripCutValue = D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED;
   desc.PrimitiveTopologyType = it->topo_type;
   desc.NumRenderTargets = 2;
   desc.RTVFormats[0] = DXGI_FORMAT_R32G32B32A32_UINT;
   desc.RTVFormats[1] = DXGI_FORMAT_R32G32B32A32_UINT;
   desc.DSVFormat = DXGI_FORMAT_UNKNOWN;
   desc.SampleDesc.Count = 1;
   desc.Flags = D3D12_PIPELINE_STATE_FLAG_NONE;
   return dev->lpVtbl->CreateGraphicsPipelineState(dev, &desc, &IID_ID3D12PipelineState, (void **)pso);
}

static void
d12p_sm60_wave(unsigned idx, ID3D12Device *dev, const D12P_SM60_WAVE_ITEM *it)
{
   const UINT64 uav_bytes = (UINT64)D12P_SM60_WAVE_PIXELS * 16u;
   const char *const names[5] = { it->vs, it->hs, it->ds, it->gs, "sm60_wave_ps" };
   const struct d12p_pso_dxil *sh[5] = { NULL, NULL, NULL, NULL, NULL };
   D12P_SM6_CAPS caps;
   D12P_DRAW_PASS pass;
   D12P_SM67_RT rt[2];
   D3D12_ROOT_PARAMETER1 param;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   ID3D12Resource *uav = NULL;
   ID3D12Resource *uav_rb = NULL;
   UINT32 pix[2][D12P_SM60_WAVE_PIXELS * 4u];
   UINT32 got_uav[D12P_SM60_WAVE_PIXELS * 4u];
   const char *stage = "pass";
   char why[256] = "";
   HRESULT hr;
   int ok = 1;

   memset(rt, 0, sizeof(rt));
   memset(pix, 0, sizeof(pix));
   memset(got_uav, 0, sizeof(got_uav));
   memset(&pass, 0, sizeof(pass));
   if (!d12p_sm6_begin(dev, it->test, D12P_SM60_MIN, "WaveOps"))
      return;
   if (!d12p_sm6_level_begin(dev, it->test))
      return;
   d12p_sm6_caps(dev, &caps);

   hr = d12p_draw_pass_create(dev, &pass);
   for (unsigned r = 0; r < 2u && SUCCEEDED(hr); r++) {
      stage = "target";
      hr = d12p_sm67_rt_create(dev, DXGI_FORMAT_R32G32B32A32_UINT, &rt[r], &stage);
   }
   if (SUCCEEDED(hr)) {
      stage = "uav";
      hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, uav_bytes, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, &uav);
      if (SUCCEEDED(hr))
         hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, uav_bytes, D3D12_RESOURCE_FLAG_NONE, &uav_rb);
      if (SUCCEEDED(hr) && (uav == NULL || uav_rb == NULL))
         hr = E_FAIL;
   }
   /* 根签名只有一个根 UAV（u0），各阶段都可见；没有输入布局，不要输入装配器的标志 */
   if (SUCCEEDED(hr)) {
      d12p_pso_fill_empty(&ver);
      memset(&param, 0, sizeof(param));
      param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
      param.Descriptor.ShaderRegister = 0;
      param.Descriptor.RegisterSpace = 0;
      param.Descriptor.Flags = D3D12_ROOT_DESCRIPTOR_FLAG_NONE;
      param.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
      ver.Desc_1_2.NumParameters = 1;
      ver.Desc_1_2.pParameters = &param;
      if (!d12p_gfx_rs_line("D12P-SM6", idx, it->test, "rs", dev, &ver, &rs, why, sizeof(why))) {
         ok = 0;
         hr = E_FAIL;
         stage = "rs";
      }
   }
   if (SUCCEEDED(hr)) {
      stage = "shader";
      for (unsigned i = 0; i < 5u; i++) {
         if (names[i] == NULL)
            continue;
         sh[i] = d12p_sm6_find(names[i]);
         if (sh[i] == NULL) {
            hr = E_FAIL;
            snprintf(why, sizeof(why), "stage=shader missing=%s", names[i]);
            ok = 0;
            break;
         }
      }
   }
   if (SUCCEEDED(hr)) {
      stage = "pso";
      hr = d12p_sm60_wave_pso(dev, rs, it, sh, &pso);
      if (SUCCEEDED(hr) && pso == NULL)
         hr = E_FAIL;
      printf("D12P-SM6 a%u test=%s stage=pso hr=0x%08lx removed=0x%08lx\n", idx, it->test, (unsigned long)hr,
             (unsigned long)dev->lpVtbl->GetDeviceRemovedReason(dev));
   }
   if (FAILED(hr) && ok) {
      ok = 0;
      snprintf(why, sizeof(why), "stage=%s hr=0x%08lx", stage, (unsigned long)hr);
   }

   if (ok) {
      ID3D12GraphicsCommandList *cl = pass.list;
      const D3D12_CPU_DESCRIPTOR_HANDLE rtv[2] = { rt[0].rtv, rt[1].rtv };
      D12P_CMD_RUN exec;
      HRESULT close_hr;

      for (unsigned r = 0; r < 2u; r++) {
         d12p_compute_transition(cl, rt[r].tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
         cl->lpVtbl->ClearRenderTargetView(cl, rt[r].rtv, d12p_sm67_rt_clear, 0, NULL);
      }
      d12p_compute_transition(cl, uav, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
      cl->lpVtbl->OMSetRenderTargets(cl, 2, rtv, FALSE, NULL);
      d12p_draw_viewport(cl, 0.0f, 0.0f, (float)D12P_SM67_RT_SIZE, (float)D12P_SM67_RT_SIZE);
      d12p_draw_scissor(cl, 0, 0, (LONG)D12P_SM67_RT_SIZE, (LONG)D12P_SM67_RT_SIZE);
      cl->lpVtbl->SetGraphicsRootSignature(cl, rs);
      cl->lpVtbl->SetGraphicsRootUnorderedAccessView(cl, 0, uav->lpVtbl->GetGPUVirtualAddress(uav));
      cl->lpVtbl->SetPipelineState(cl, pso);
      cl->lpVtbl->IASetPrimitiveTopology(cl, it->topo);
      cl->lpVtbl->DrawInstanced(cl, it->draw_vertices, 1, 0, 0);
      for (unsigned r = 0; r < 2u; r++)
         d12p_sm67_rt_copy(cl, &rt[r]);
      d12p_compute_transition(cl, uav, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
      cl->lpVtbl->CopyBufferRegion(cl, uav_rb, 0, uav, 0, uav_bytes);
      close_hr = cl->lpVtbl->Close(cl);
      memset(&exec, 0, sizeof(exec));
      d12p_cmd_execute_wait(dev, pass.queue, cl, &exec);
      printf("D12P-SM6 a%u test=%s stage=run close_hr=0x%08lx fence_hr=0x%08lx wait=%lu\n", idx, it->test,
             (unsigned long)close_hr, (unsigned long)exec.fence_hr, (unsigned long)exec.wait);
      if (FAILED(close_hr) || exec.wait != WAIT_OBJECT_0) {
         ok = 0;
         snprintf(why, sizeof(why), "stage=run close_hr=0x%08lx wait=%lu", (unsigned long)close_hr,
                  (unsigned long)exec.wait);
      }
   }
   if (ok) {
      D3D12_RANGE all;
      void *p = NULL;

      for (unsigned r = 0; r < 2u && ok; r++) {
         if (!d12p_sm67_rt_read(&rt[r], pix[r])) {
            ok = 0;
            snprintf(why, sizeof(why), "stage=read target=%u", r);
         }
      }
      all.Begin = 0;
      all.End = (SIZE_T)uav_bytes;
      if (ok) {
         hr = uav_rb->lpVtbl->Map(uav_rb, 0, &all, &p);
         if (FAILED(hr) || p == NULL) {
            ok = 0;
            snprintf(why, sizeof(why), "stage=map_uav hr=0x%08lx", (unsigned long)hr);
         } else {
            memcpy(got_uav, p, sizeof(got_uav));
            uav_rb->lpVtbl->Unmap(uav_rb, 0, NULL);
         }
      }
   }
   if (ok) {
      unsigned groups = 0;
      char sizes[96] = "";
      size_t used = 0;

      ok = d12p_sm60_wave_judge(it->calls, caps.lanes_max, pix[0], pix[1], got_uav, why, sizeof(why));
      /* 明细：各波（以 p 为 0 的调用为代表）的 f 与大小，供开发板判读通道组成 */
      for (unsigned v = 0; v < it->calls; v++) {
         const UINT32 *w = &pix[0][v * 4u];

         if (w[1] != 0u || w[0] == 0u)
            continue;
         groups++;
         if (used < sizeof(sizes))
            used += (size_t)snprintf(sizes + used, sizeof(sizes) - used, "%s%lu:%lu", groups > 1u ? "," : "",
                                     (unsigned long)w[2], (unsigned long)w[0]);
      }
      printf("D12P-SM6 a%u test=%s calls=%u lanes_max=%u groups=%u waves=%s\n", idx, it->test, it->calls,
             caps.lanes_max, groups, sizes[0] != '\0' ? sizes : "-");
   }
   d12p_test(it->test, ok, ok ? "" : why);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (uav_rb != NULL)
      uav_rb->lpVtbl->Release(uav_rb);
   if (uav != NULL)
      uav->lpVtbl->Release(uav);
   for (unsigned r = 0; r < 2u; r++)
      d12p_sm67_rt_destroy(&rt[r]);
   d12p_draw_pass_destroy(&pass);
}

static void
d12p_sm60_wave_vs(unsigned idx, ID3D12Device *dev)
{
   d12p_sm60_wave(idx, dev, &d12p_sm60_wave_items[0]);
}

static void
d12p_sm60_wave_ds(unsigned idx, ID3D12Device *dev)
{
   d12p_sm60_wave(idx, dev, &d12p_sm60_wave_items[1]);
}

static void
d12p_sm60_wave_gs(unsigned idx, ID3D12Device *dev)
{
   d12p_sm60_wave(idx, dev, &d12p_sm60_wave_items[2]);
}

/* -sm6 的门：每台设备一行能力，然后各项照常运行。设备已由公共运行器建出，本门不拒绝任何
 * 适配器（各项自己按最高着色器模型与能力位打 SKIP）。 */
static int
d12p_sm6_gate(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   D12P_SM6_CAPS caps;
   char sm_txt[16] = "none";

   (void)ctx;
   d12p_sm6_caps(dev, &caps);
   if (SUCCEEDED(caps.sm_hr))
      d12p_sm6_name(caps.sm, sm_txt, sizeof(sm_txt));
   printf("D12P-SM6 a%u highest=%s wave_ops=%u lanes=%u..%u native16=%u binding_tier=%u "
          "int64_atomic_groupshared=%u int64_atomic_typed=%u adv_tex=%u writeable_msaa=%u cmp_grad_bias=%u "
          "bary=%u ext_cmd_info=%u sm_hr=0x%08lx opt0_hr=0x%08lx opt1_hr=0x%08lx opt4_hr=0x%08lx opt9_hr=0x%08lx "
          "opt14_hr=0x%08lx opt21_hr=0x%08lx\n",
          idx, sm_txt, caps.wave_ops, caps.lanes_min, caps.lanes_max, caps.native16, caps.binding_tier,
          caps.int64_groupshared, caps.int64_typed, caps.adv_tex, caps.writeable_msaa, caps.cmp_grad_bias,
          caps.bary, caps.ext_cmd_info, (unsigned long)caps.sm_hr, (unsigned long)caps.opt0_hr,
          (unsigned long)caps.opt1_hr, (unsigned long)caps.opt4_hr, (unsigned long)caps.opt9_hr,
          (unsigned long)caps.opt14_hr, (unsigned long)caps.opt21_hr);
   return 1;
}

/* -sm6 的子测试，按运行次序 */
static const D12P_SUBTEST d12p_sm6_tests[] = {
   { "sm6_wave_match", d12p_sm6_wave_match, NULL },
   { "sm6_wave_multiprefix", d12p_sm6_wave_multiprefix, NULL },
   { "sm6_fp16", d12p_sm6_fp16, NULL },
   { "sm6_denorm", d12p_sm6_denorm, NULL },
   { "sm6_dot4add", d12p_sm6_dot4add, NULL },
   { "sm6_int64_atomic", d12p_sm6_int64_atomic, NULL },
   { "sm6_wavesize16", d12p_sm6_wavesize16, NULL },
   { "sm66_deriv_1d", d12p_sm66_deriv_1d, NULL },
   { "sm66_deriv_2d", d12p_sm66_deriv_2d, NULL },
   { "sm66_calc_lod", d12p_sm66_calc_lod, NULL },
   { "sm66_pack", d12p_sm66_pack, NULL },
   { "sm66_helper_cs", d12p_sm66_helper_cs, NULL },
   { "sm66_int64_heap", d12p_sm66_int64_heap, NULL },
   { "sm67_quad_vote", d12p_sm67_quad_vote, NULL },
   { "sm67_helper_ps", d12p_sm67_helper_ps, NULL },
   { "sm67_cmp_level", d12p_sm67_cmp_level, NULL },
   { "sm67_raw_gather", d12p_sm67_raw_gather, NULL },
   { "sm67_prog_offset", d12p_sm67_prog_offset, NULL },
   { "sm67_int_sample", d12p_sm67_int_sample, NULL },
   { "sm67_msaa_uav", d12p_sm67_msaa_uav, NULL },
   { "sm68_cmp", d12p_sm68_cmp, NULL },
   { "sm68_start_vertex", d12p_sm68_start_vertex, NULL },
   { "sm61_bary", d12p_sm61_bary, NULL },
   { "sm61_attr_at_vertex", d12p_sm61_attr_at_vertex, NULL },
   { "sm61_bary_strip", d12p_sm61_bary_strip, NULL },
   { "sm68_cmp_sampler_bias", d12p_sm68_cmp_sampler_bias, NULL },
   { "sm67_raw_gather64", d12p_sm67_raw_gather64, NULL },
   { "sm67_msaa_uav_rect", d12p_sm67_msaa_uav_rect, NULL },
   { "bt3_unpopulated", d12p_sm6_bt3_unpopulated, NULL },
   { "bt3_heap_srv_uav", d12p_sm6_bt3_heap_srv_uav, NULL },
   { "bt3_heap_sampler", d12p_sm6_bt3_heap_sampler, NULL },
   { "sm69_isspecial_f16", d12p_sm6_sm69_isspecial_f16, NULL },
   { "sm69_long_vector8", d12p_sm6_sm69_long_vector8, NULL },
   { "sm66_typed_i64_tex", d12p_sm66_typed_i64_tex, NULL },
   { "sm66_typed_i64_buf", d12p_sm66_typed_i64_buf, NULL },
   { "sm66_typed_i64_cmpxchg", d12p_sm66_typed_i64_cmpxchg, NULL },
   { "sm60_wave_vs", d12p_sm60_wave_vs, NULL },
   { "sm60_wave_ds", d12p_sm60_wave_ds, NULL },
   { "sm60_wave_gs", d12p_sm60_wave_gs, NULL },
};
static const D12P_GROUP d12p_sm6_group = {
   d12p_sm6_tests, (unsigned)(sizeof(d12p_sm6_tests) / sizeof(d12p_sm6_tests[0])), d12p_sm6_gate,
};

#endif
