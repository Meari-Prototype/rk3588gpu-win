/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_tex.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-TEST-PGFX
 *
 * d3d12probe 的 -tex 组（模块文档 docs\d3d12\testing\probe-graphics\）。
 *
 * 本文件由 d3d12probe.c 在共用的小工具之后包含一次，不单独编译：用那里的适配器表
 * （g_ad、g_nad）、建设备的调用（d12p_create12 与 D12P_DLLNOTES）、请求的功能等级表
 * （g_req_levels）以及判定与输出（d12p_test）。每个适配器建一次 1_0_CORE 设备，查询
 * 最高功能等级：低于 11_0 时运行时只收缓冲资源，纹理子测试不执行，打 SKIP 与等级。
 *
 * 子测试：
 *   tex_fmt    42 个格式的 FORMAT_SUPPORT 与 FORMAT_INFO，8 个渲染目标格式在 1、2、
 *              4、8、16 采样下的 MULTISAMPLE_QUALITY_LEVELS，全部打印；判两项：
 *              R8G8B8A8_UNORM 须含二维纹理、渲染目标与采样三位，其 4 采样质量档
 *              不少于 1；
 *   tex_alloc  一维、二维、二维数组、三维、立方、15 级 mip、4 采样、BC1 与带深度
 *              模板标志的 R32_TYPELESS 九种描述的 GetResourceAllocationInfo，判大小
 *              大于 0 且对齐是 4 KiB、64 KiB 或 4 MiB；再各请求一次 4 KiB 对齐的
 *              小纹理与带渲染目标标志的同尺寸纹理，只打印对齐；
 *   tex_create 默认堆上九种提交纹理（一维、二维、二维数组、三维、立方、带 mip、
 *              BC1、D32_FLOAT、D24_UNORM_S8_UINT），判 CreateCommittedResource
 *              成功；16384×16384 的两种格式与 2048³ 的 R8_UNORM 只打印 hr；
 *              GetCopyableFootprints 打印两例（单 mip 与 9 级 mip 链）；
 *   tex_placed 查 D3D12_FEATURE_D3D12_OPTIONS 的 ResourceHeapTier：层级 2 时一个
 *              堆里放缓冲、普通纹理与渲染目标纹理，层级 1 时三类各用自己的堆；另在
 *              同一偏移放两张纹理；判全部建出；
 *   tex_msaa   4 与 8 采样的渲染目标纹理须建出；2 与 16 采样按
 *              MULTISAMPLE_QUALITY_LEVELS 的回答判：回答 0 时建立须失败，回答非 0 时
 *              须成功；
 *   tex_cpu    架构不是 UMA 时打 SKIP（自定义 L0 堆只在 UMA 架构上可用）。UMA 时在
 *              WRITE_BACK 与 WRITE_COMBINE 两种页面属性的自定义 L0 堆上各建一张
 *              256×256 的二维纹理（未知布局），WriteToSubresource 写递增图样，再
 *              ReadFromSubresource 读回，逐字节一致；
 *   tex_cpu_shapes 与 tex_cpu 同样的两种堆与 UMA 条件，各建四张 R8G8B8A8_UNORM 纹理：
 *              二维 64×64 3 级 mip、二维 64×64 数组 2 层、三维 32×32×8、一维 256；
 *              逐子资源 WriteToSubresource 写入按子资源编号区分的图样，全部写完再
 *              逐子资源 ReadFromSubresource 读回，各子资源逐字节一致；
 *   tex_loop   1024×1024 带完整 11 级 mip 链的提交纹理与放置纹理各建拆 200 次，打印
 *              建出次数与循环前后的句柄数、私有字节数，只打印不判定；
 *   tex_views  建十种带视图标志的纹理（一维、二维、二维数组、三维、立方、9 级
 *              mip、BC1、D32_FLOAT、D24_UNORM_S8_UINT 与 R32_UINT），在 CPU 侧与
 *              着色器可见的 CBV/SRV/UAV 堆上写 SRV、UAV，在 CPU 侧的 RTV、DSV 堆上
 *              写 RTV、DSV，覆盖 mip 与层的子范围、分量映射（含全强制 0 与全强制 1）
 *              与平面切片，再 CopyDescriptorsSimple 一次；设备未移除为通过；
 *   tex_sampler 在着色器可见的采样器堆上写 21 个采样器：12 种过滤、五种寻址、一个
 *              比较采样器、各向异性 16、浮点边框色与整数边框色各一个；整数边框色
 *              没有单独的能力位，需要 6.7 的着色器模型与 ID3D12Device11，缺一时打
 *              SKIP 与模型。另建一个带两个静态采样器的根签名；设备未移除为通过；
 *   tex_minlod 架构不是 UMA 时打 SKIP。4x4、三级 mip 的 R8G8B8A8_UNORM 纹理每级一种
 *              颜色，计算着色器 cs_tex_minlod 在纹理中心 SampleLevel(0)：SRV 的
 *              ResourceMinLODClamp 取 0、1、1.5，采样器（MIN_MAG_POINT_MIP_LINEAR）的
 *              MinLOD 取 0、2，六种组合都按 max(资源值, 采样器值) 比对读回的颜色
 *              （1.5 是第 1、2 级各半的混合，逐字节容差 2）。只派发计算着色器，不绘制。
 *   tex_cast_caps 查 D3D12_FEATURE_D3D12_OPTIONS12 的 RelaxedFormatCastingSupported 与
 *              D3D12_FEATURE_D3D12_OPTIONS3 的 CastingFullyTypedFormatSupported，两个
 *              取值都打印；前者为 1 时通过；
 *   tex_cast_rtv 三张 64×64 的 R8G8B8A8_UNORM 渲染目标，可转换格式表分别为
 *              {R32_UINT}、{R8G8B8A8_UINT} 与 {R8G8B8A8_UINT, R32_UINT}；各按表内格式
 *              建 RTV 清除（R32_UINT 清 0x11223340、R8G8B8A8_UINT 清 (1,2,3,4)），再
 *              按资源格式清一次 (1.0,0.25,0.75,0.0)，每次清除后拷进回读缓冲，整面
 *              64×64 与期望字节比对（40 33 22 11、01 02 03 04、ff 40 bf 00）；
 *   tex_cast_bad R8G8B8A8_UNORM 带表 {R16_UINT}：建立须回 E_INVALIDARG；
 *   tex_cast_bc BC1_UNORM 256×256、一级 mip、带表 {R32G32_UINT}：建成后建一个
 *              R32G32_UINT 的 SRV，设备未移除为通过。
 *   后三项在运行时报告 RelaxedFormatCastingSupported 为 0 时各打一行 SKIP 与
 *   reason=relaxed_casting_0，查询失败时打 SKIP 与 options12_hr。
 *
 * 建不成设备或最高功能等级查询失败时十五个子测试都打 SKIP，不计入 RESULT 的 pass
 * 与 fail；tex_cpu、tex_cpu_shapes 与 tex_minlod 在非 UMA 架构上另打一行 SKIP，同样
 * 不计入。本组查询能力与分配信息，建拆纹理、视图、采样器、堆与根签名，tex_minlod
 * 另派发计算着色器读回一个缓冲；tex_cast_rtv 与 tex_cast_bc 建拆资源、RTV 与命令
 * 列表；建完即拆。不开窗口，不绘制，不改注册表。
 */
#ifndef D12PROBE_TEX_H
#define D12PROBE_TEX_H

/* tex_minlod 用 -gsh 组的 cs_tex_minlod 容器（同一张着色器表，头文件有包含保护）。 */
#include "d3d12probe_gsh_dxil.h"

/*
 * GetResourceAllocationInfo 按值返回 16 字节的结构；Windows 的 C 接口用输出参数
 * RetVal 接收它。本程序按 C 编译，且没有定义 COBJMACROS，d3d12.h 里的同名宏
 * 因此没有展开。这里按该头的 _WIN32 写法补上，调用处传 RetVal。
 */
#ifndef ID3D12Device_GetResourceAllocationInfo
#define ID3D12Device_GetResourceAllocationInfo(This, RetVal, visibleMask, numResourceDescs, pResourceDescs) \
   ((This)->lpVtbl->GetResourceAllocationInfo((This), (RetVal), (visibleMask), (numResourceDescs), (pResourceDescs)))
#endif

/* -tex 的子测试个数。建不成设备时按这个顺序输出 SKIP */
#define D12P_TEX_NTEST 15u

/* tex_fmt 判 R8G8B8A8_UNORM 的三位：二维纹理、渲染目标与采样（着色器采样） */
#define D12P_TEX_R8G8B8A8_BITS \
   (D3D12_FORMAT_SUPPORT1_TEXTURE2D | D3D12_FORMAT_SUPPORT1_RENDER_TARGET | D3D12_FORMAT_SUPPORT1_SHADER_SAMPLE)

/* -tex 的子测试名。与 d12p_tex_mode 的调用顺序相同 */
static const char *const d12p_tex_test_names[D12P_TEX_NTEST] = {
   "tex_fmt",
   "tex_alloc",
   "tex_create",
   "tex_placed",
   "tex_msaa",
   "tex_cpu",
   "tex_cpu_shapes",
   "tex_loop",
   "tex_views",
   "tex_sampler",
   "tex_minlod",
   "tex_cast_caps",
   "tex_cast_rtv",
   "tex_cast_bad",
   "tex_cast_bc",
};

/*
 * tex_fmt 的格式表。覆盖：四通道的 R32G32B32A32_TYPELESS、R32G32B32A32_FLOAT、
 * R16G16B16A16_FLOAT 与 R16G16B16A16_UNORM、四个深度族、8～32 位各宽度的
 * 类型化格式、压缩格式 BC1～BC7 与 B5/B8 的四个格式；UNKNOWN 是格式号 0 的
 * 真实取值。格式号逐字取自 SDK 的 shared\dxgiformat.h。
 */
static const DXGI_FORMAT d12p_tex_formats[] = {
   DXGI_FORMAT_UNKNOWN,
   DXGI_FORMAT_R32G32B32A32_TYPELESS,
   DXGI_FORMAT_R32G32B32A32_FLOAT,
   DXGI_FORMAT_R16G16B16A16_FLOAT,
   DXGI_FORMAT_R16G16B16A16_UNORM,
   DXGI_FORMAT_R32G32_TYPELESS,
   DXGI_FORMAT_R32G32_FLOAT,
   DXGI_FORMAT_R32G8X24_TYPELESS,
   DXGI_FORMAT_R10G10B10A2_TYPELESS,
   DXGI_FORMAT_R10G10B10A2_UNORM,
   DXGI_FORMAT_R11G11B10_FLOAT,
   DXGI_FORMAT_R8G8B8A8_TYPELESS,
   DXGI_FORMAT_R8G8B8A8_UNORM,
   DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,
   DXGI_FORMAT_R16G16_TYPELESS,
   DXGI_FORMAT_R16G16_FLOAT,
   DXGI_FORMAT_R32_TYPELESS,
   DXGI_FORMAT_D32_FLOAT,
   DXGI_FORMAT_R32_FLOAT,
   DXGI_FORMAT_R32_UINT,
   DXGI_FORMAT_R24G8_TYPELESS,
   DXGI_FORMAT_D24_UNORM_S8_UINT,
   DXGI_FORMAT_R16_TYPELESS,
   DXGI_FORMAT_R16_FLOAT,
   DXGI_FORMAT_D16_UNORM,
   DXGI_FORMAT_R8_TYPELESS,
   DXGI_FORMAT_R8_UNORM,
   DXGI_FORMAT_R8_UINT,
   DXGI_FORMAT_A8_UNORM,
   DXGI_FORMAT_R9G9B9E5_SHAREDEXP,
   DXGI_FORMAT_BC1_TYPELESS,
   DXGI_FORMAT_BC1_UNORM,
   DXGI_FORMAT_BC2_UNORM,
   DXGI_FORMAT_BC3_UNORM,
   DXGI_FORMAT_BC4_UNORM,
   DXGI_FORMAT_BC5_UNORM,
   DXGI_FORMAT_BC6H_SF16,
   DXGI_FORMAT_BC7_UNORM,
   DXGI_FORMAT_B5G6R5_UNORM,
   DXGI_FORMAT_B5G5R5A1_UNORM,
   DXGI_FORMAT_B8G8R8A8_UNORM,
   DXGI_FORMAT_B8G8R8X8_UNORM,
};

/* tex_fmt 的多重采样格式表：覆盖常用于渲染目标的 8 个格式 */
static const DXGI_FORMAT d12p_tex_rt_formats[8] = {
   DXGI_FORMAT_R8G8B8A8_UNORM,
   DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,
   DXGI_FORMAT_B8G8R8A8_UNORM,
   DXGI_FORMAT_R10G10B10A2_UNORM,
   DXGI_FORMAT_R11G11B10_FLOAT,
   DXGI_FORMAT_R16G16B16A16_FLOAT,
   DXGI_FORMAT_R32G32B32A32_FLOAT,
   DXGI_FORMAT_R16_FLOAT,
};

/* tex_fmt 的采样数：1 与 2、4、8、16 四个采样档 */
static const unsigned d12p_tex_sample_counts[5] = { 1u, 2u, 4u, 8u, 16u };

static const char *
d12p_tex_format_name(DXGI_FORMAT format)
{
   switch (format) {
   case DXGI_FORMAT_UNKNOWN: return "UNKNOWN";
   case DXGI_FORMAT_R32G32B32A32_TYPELESS: return "R32G32B32A32_TYPELESS";
   case DXGI_FORMAT_R32G32B32A32_FLOAT: return "R32G32B32A32_FLOAT";
   case DXGI_FORMAT_R16G16B16A16_FLOAT: return "R16G16B16A16_FLOAT";
   case DXGI_FORMAT_R16G16B16A16_UNORM: return "R16G16B16A16_UNORM";
   case DXGI_FORMAT_R32G32_TYPELESS: return "R32G32_TYPELESS";
   case DXGI_FORMAT_R32G32_FLOAT: return "R32G32_FLOAT";
   case DXGI_FORMAT_R32G32_UINT: return "R32G32_UINT";
   case DXGI_FORMAT_R32G8X24_TYPELESS: return "R32G8X24_TYPELESS";
   case DXGI_FORMAT_D32_FLOAT_S8X24_UINT: return "D32_FLOAT_S8X24_UINT";
   case DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS: return "R32_FLOAT_X8X24_TYPELESS";
   case DXGI_FORMAT_X32_TYPELESS_G8X24_UINT: return "X32_TYPELESS_G8X24_UINT";
   case DXGI_FORMAT_R10G10B10A2_TYPELESS: return "R10G10B10A2_TYPELESS";
   case DXGI_FORMAT_R10G10B10A2_UNORM: return "R10G10B10A2_UNORM";
   case DXGI_FORMAT_R11G11B10_FLOAT: return "R11G11B10_FLOAT";
   case DXGI_FORMAT_R8G8B8A8_TYPELESS: return "R8G8B8A8_TYPELESS";
   case DXGI_FORMAT_R8G8B8A8_UNORM: return "R8G8B8A8_UNORM";
   case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: return "R8G8B8A8_UNORM_SRGB";
   case DXGI_FORMAT_R8G8B8A8_UINT: return "R8G8B8A8_UINT";
   case DXGI_FORMAT_R16G16_TYPELESS: return "R16G16_TYPELESS";
   case DXGI_FORMAT_R16G16_FLOAT: return "R16G16_FLOAT";
   case DXGI_FORMAT_R32_TYPELESS: return "R32_TYPELESS";
   case DXGI_FORMAT_D32_FLOAT: return "D32_FLOAT";
   case DXGI_FORMAT_R32_FLOAT: return "R32_FLOAT";
   case DXGI_FORMAT_R32_UINT: return "R32_UINT";
   case DXGI_FORMAT_R24G8_TYPELESS: return "R24G8_TYPELESS";
   case DXGI_FORMAT_D24_UNORM_S8_UINT: return "D24_UNORM_S8_UINT";
   case DXGI_FORMAT_R24_UNORM_X8_TYPELESS: return "R24_UNORM_X8_TYPELESS";
   case DXGI_FORMAT_X24_TYPELESS_G8_UINT: return "X24_TYPELESS_G8_UINT";
   case DXGI_FORMAT_R16_TYPELESS: return "R16_TYPELESS";
   case DXGI_FORMAT_R16_FLOAT: return "R16_FLOAT";
   case DXGI_FORMAT_R16_UINT: return "R16_UINT";
   case DXGI_FORMAT_D16_UNORM: return "D16_UNORM";
   case DXGI_FORMAT_R8_TYPELESS: return "R8_TYPELESS";
   case DXGI_FORMAT_R8_UNORM: return "R8_UNORM";
   case DXGI_FORMAT_R8_UINT: return "R8_UINT";
   case DXGI_FORMAT_A8_UNORM: return "A8_UNORM";
   case DXGI_FORMAT_R9G9B9E5_SHAREDEXP: return "R9G9B9E5_SHAREDEXP";
   case DXGI_FORMAT_BC1_TYPELESS: return "BC1_TYPELESS";
   case DXGI_FORMAT_BC1_UNORM: return "BC1_UNORM";
   case DXGI_FORMAT_BC2_UNORM: return "BC2_UNORM";
   case DXGI_FORMAT_BC3_UNORM: return "BC3_UNORM";
   case DXGI_FORMAT_BC4_UNORM: return "BC4_UNORM";
   case DXGI_FORMAT_BC5_UNORM: return "BC5_UNORM";
   case DXGI_FORMAT_BC6H_SF16: return "BC6H_SF16";
   case DXGI_FORMAT_BC7_UNORM: return "BC7_UNORM";
   case DXGI_FORMAT_B5G6R5_UNORM: return "B5G6R5_UNORM";
   case DXGI_FORMAT_B5G5R5A1_UNORM: return "B5G5R5A1_UNORM";
   case DXGI_FORMAT_B8G8R8A8_UNORM: return "B8G8R8A8_UNORM";
   case DXGI_FORMAT_B8G8R8X8_UNORM: return "B8G8R8X8_UNORM";
   default: return "other";
   }
}

/* 建不成设备：十五个子测试各打一行 SKIP 与建设备的 hr，不判定、不计数 */
static void
d12p_tex_skip(unsigned idx, unsigned long hr)
{
   for (unsigned i = 0; i < D12P_TEX_NTEST; i++)
      printf("TEST %-12s SKIP a%u hr=0x%08lx\n", d12p_tex_test_names[i], idx, hr);
}

/* 最高功能等级低于 11_0：十五个子测试各打一行 SKIP 与等级，不判定、不计数 */
static void
d12p_tex_skip_level(unsigned idx, unsigned max_fl)
{
   for (unsigned i = 0; i < D12P_TEX_NTEST; i++)
      printf("TEST %-12s SKIP a%u max_fl=0x%x\n", d12p_tex_test_names[i], idx, max_fl);
}

/*
 * tex_fmt：对格式表逐个查 FORMAT_SUPPORT 与 FORMAT_INFO，对渲染目标格式逐个查
 * MULTISAMPLE_QUALITY_LEVELS，全部打印。查询失败时只写 hr、不写字段：失败时驱动
 * 可能未写入结构，写了会把垃圾当成结果。返回时判定一行。
 */
static void
d12p_tex_fmt(unsigned idx, ID3D12Device *dev)
{
   char why[320] = "";
   const unsigned n = (unsigned)(sizeof(d12p_tex_formats) / sizeof(d12p_tex_formats[0]));

   for (unsigned i = 0; i < n; i++) {
      const DXGI_FORMAT f = d12p_tex_formats[i];
      D3D12_FEATURE_DATA_FORMAT_SUPPORT fs;
      D3D12_FEATURE_DATA_FORMAT_INFO fi;
      HRESULT shr, ihr;

      memset(&fs, 0, sizeof(fs));
      fs.Format = f;
      shr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_FORMAT_SUPPORT, &fs, (UINT)sizeof(fs));
      memset(&fi, 0, sizeof(fi));
      fi.Format = f;
      ihr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_FORMAT_INFO, &fi, (UINT)sizeof(fi));
      printf("D12P-TEX a%u test=tex_fmt format=%u name=%s support_hr=0x%08lx", idx, (unsigned)f,
             d12p_tex_format_name(f), (unsigned long)shr);
      if (SUCCEEDED(shr))
         printf(" support1=0x%08x support2=0x%08x", (unsigned)fs.Support1, (unsigned)fs.Support2);
      printf(" info_hr=0x%08lx", (unsigned long)ihr);
      if (SUCCEEDED(ihr))
         printf(" planes=%u", (unsigned)fi.PlaneCount);
      printf("\n");

      /* 判定只在 R8G8B8A8_UNORM 上做；其余格式只打印（能力位是被测结果） */
      if (f == DXGI_FORMAT_R8G8B8A8_UNORM) {
         if (!SUCCEEDED(shr))
            snprintf(why, sizeof(why), "format=%u support_hr=0x%08lx", (unsigned)f, (unsigned long)shr);
         else if ((fs.Support1 & D12P_TEX_R8G8B8A8_BITS) != D12P_TEX_R8G8B8A8_BITS)
            snprintf(why, sizeof(why), "format=%u support1=0x%08x missing=0x%08x", (unsigned)f, (unsigned)fs.Support1,
                     (unsigned)(D12P_TEX_R8G8B8A8_BITS & ~fs.Support1));
      }
   }

   for (unsigned i = 0; i < 8u; i++) {
      const DXGI_FORMAT f = d12p_tex_rt_formats[i];
      for (unsigned s = 0; s < 5u; s++) {
         D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS ms;
         HRESULT hr;

         memset(&ms, 0, sizeof(ms));
         ms.Format = f;
         ms.SampleCount = d12p_tex_sample_counts[s];
         ms.Flags = D3D12_MULTISAMPLE_QUALITY_LEVELS_FLAG_NONE;
         hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS, &ms, (UINT)sizeof(ms));
         printf("D12P-TEX a%u test=tex_fmt msaa format=%u name=%s count=%u hr=0x%08lx", idx, (unsigned)f,
                d12p_tex_format_name(f), d12p_tex_sample_counts[s], (unsigned long)hr);
         if (SUCCEEDED(hr))
            printf(" quality=%u", ms.NumQualityLevels);
         printf("\n");

         /* 判定只在 R8G8B8A8_UNORM 的 4 采样上做 */
         if (f == DXGI_FORMAT_R8G8B8A8_UNORM && d12p_tex_sample_counts[s] == 4u) {
            if (!SUCCEEDED(hr))
               snprintf(why, sizeof(why), "format=%u count=%u msaa_hr=0x%08lx", (unsigned)f,
                        d12p_tex_sample_counts[s], (unsigned long)hr);
            else if (ms.NumQualityLevels < 1u)
               snprintf(why, sizeof(why), "format=%u count=%u quality=%u", (unsigned)f,
                        d12p_tex_sample_counts[s], ms.NumQualityLevels);
         }
      }
   }

   d12p_test("tex_fmt", why[0] == '\0', why);
}

/*
 * tex_alloc 的一次查询：一种描述算一次分配信息。judge 为 1 时大小须大于 0 且对齐
 * 是 4 KiB、64 KiB 或 4 MiB；为 0 时只打印。alignment 是描述里请求的对齐，0 表示
 * 由运行时定。D3D12 的资源描述没有立方维度：立方纹理是二维纹理加 6 层，布局与
 * 分配与同尺寸的二维数组相同。
 */
typedef struct D12P_TEX_ALLOCCASE {
   const char *kind;
   D3D12_RESOURCE_DIMENSION dimension;
   UINT64 width;
   UINT height;
   UINT16 depth_or_layers;
   UINT16 mips;
   DXGI_FORMAT format;
   unsigned samples;
   D3D12_RESOURCE_FLAGS flags;
   UINT alignment;
   int judge;
} D12P_TEX_ALLOCCASE;

static const D12P_TEX_ALLOCCASE d12p_tex_alloc_cases[] = {
   { "1d", D3D12_RESOURCE_DIMENSION_TEXTURE1D, 256, 1, 1, 1, DXGI_FORMAT_R8_UNORM, 1, D3D12_RESOURCE_FLAG_NONE, 0, 1 },
   { "2d", D3D12_RESOURCE_DIMENSION_TEXTURE2D, 256, 256, 1, 1, DXGI_FORMAT_R8_UNORM, 1, D3D12_RESOURCE_FLAG_NONE, 0, 1 },
   { "2d_array", D3D12_RESOURCE_DIMENSION_TEXTURE2D, 256, 256, 4, 1, DXGI_FORMAT_R8_UNORM, 1,
     D3D12_RESOURCE_FLAG_NONE, 0, 1 },
   { "3d", D3D12_RESOURCE_DIMENSION_TEXTURE3D, 32, 32, 32, 1, DXGI_FORMAT_R8_UNORM, 1, D3D12_RESOURCE_FLAG_NONE, 0, 1 },
   { "cube", D3D12_RESOURCE_DIMENSION_TEXTURE2D, 256, 256, 6, 1, DXGI_FORMAT_R8_UNORM, 1, D3D12_RESOURCE_FLAG_NONE,
     0, 1 },
   { "mips15", D3D12_RESOURCE_DIMENSION_TEXTURE2D, 16384, 16384, 1, D3D12_REQ_MIP_LEVELS, DXGI_FORMAT_R8_UNORM, 1,
     D3D12_RESOURCE_FLAG_NONE, 0, 1 },
   /*
    * msaa4 带渲染目标标志：D3D12 规定多重采样纹理须带 ALLOW_RENDER_TARGET 或
    * DENY_SHADER_RESOURCE，不带时运行时拒绝描述、把大小写成全 1（电脑实测 WARP
    * 在 1_0_CORE 与 11_0 两档设备上同样拒绝）。
    */
   { "msaa4", D3D12_RESOURCE_DIMENSION_TEXTURE2D, 256, 256, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, 4,
     D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, 0, 1 },
   { "bc1", D3D12_RESOURCE_DIMENSION_TEXTURE2D, 256, 256, 1, 1, DXGI_FORMAT_BC1_UNORM, 1, D3D12_RESOURCE_FLAG_NONE,
     0, 1 },
   { "ds_r32", D3D12_RESOURCE_DIMENSION_TEXTURE2D, 256, 256, 1, 1, DXGI_FORMAT_R32_TYPELESS, 1,
     D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL, 0, 1 },
   /* small 与 small_rt 只打印对齐：4 KiB 是请求值，返回的对齐随适配器的层级回答变化 */
   { "small", D3D12_RESOURCE_DIMENSION_TEXTURE2D, 64, 64, 1, 1, DXGI_FORMAT_R8_UNORM, 1, D3D12_RESOURCE_FLAG_NONE,
     D3D12_SMALL_RESOURCE_PLACEMENT_ALIGNMENT, 0 },
   { "small_rt", D3D12_RESOURCE_DIMENSION_TEXTURE2D, 64, 64, 1, 1, DXGI_FORMAT_R8_UNORM, 1,
     D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, 0, 0 },
};

/* tex_alloc：对用例表逐个查 GetResourceAllocationInfo，返回时判定一行 */
static void
d12p_tex_alloc(unsigned idx, ID3D12Device *dev)
{
   char why[320] = "";
   const unsigned n = (unsigned)(sizeof(d12p_tex_alloc_cases) / sizeof(d12p_tex_alloc_cases[0]));

   for (unsigned i = 0; i < n; i++) {
      const D12P_TEX_ALLOCCASE *c = &d12p_tex_alloc_cases[i];
      D3D12_RESOURCE_DESC desc;
      D3D12_RESOURCE_ALLOCATION_INFO info;
      UINT64 size, align;

      memset(&desc, 0, sizeof(desc));
      desc.Dimension = c->dimension;
      desc.Alignment = c->alignment;
      desc.Width = c->width;
      desc.Height = c->height;
      desc.DepthOrArraySize = c->depth_or_layers;
      desc.MipLevels = c->mips;
      desc.Format = c->format;
      desc.SampleDesc.Count = c->samples;
      desc.SampleDesc.Quality = 0;
      desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
      desc.Flags = c->flags;
      memset(&info, 0, sizeof(info));
      ID3D12Device_GetResourceAllocationInfo(dev, &info, 0, 1, &desc);
      size = info.SizeInBytes;
      align = info.Alignment;
      printf("D12P-TEX a%u test=tex_alloc kind=%s format=%s requested_align=%u size=%llu align=%llu\n", idx, c->kind,
             d12p_tex_format_name(c->format), c->alignment, (unsigned long long)size, (unsigned long long)align);

      if (c->judge) {
         /* 查询失败时运行时把大小写成全 1，与 0 一样不是有效答案 */
         if (size == 0ull || size == 0xffffffffffffffffull) {
            if (why[0] == '\0')
               snprintf(why, sizeof(why), "kind=%s size=%llu", c->kind, (unsigned long long)size);
         } else if (align != D3D12_SMALL_RESOURCE_PLACEMENT_ALIGNMENT &&
                    align != D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT &&
                    align != D3D12_DEFAULT_MSAA_RESOURCE_PLACEMENT_ALIGNMENT) {
            if (why[0] == '\0')
               snprintf(why, sizeof(why), "kind=%s align=%llu", c->kind, (unsigned long long)align);
         }
      }
   }

   d12p_test("tex_alloc", why[0] == '\0', why);
}

/*
 * ---- tex_create、tex_placed 与 tex_msaa 的共用写法 --------------------------
 * 三个子测试都按资源描述建对象，用完即拆。默认堆的提交纹理从 COMMON 开始；
 * 纹理的立方体在 D3D12 里没有单独的维度：立方纹理是二维纹理加 6 层。
 */

/* 纹理的资源描述：未知布局、质量为 0；一维、二维与三维的 Height 与 DepthOrArraySize
 * 按 D3D12 的规则填，一维的 Height 是 1。 */
static void
d12p_tex_texture_desc(D3D12_RESOURCE_DESC *desc, D3D12_RESOURCE_DIMENSION dimension, UINT64 width, UINT height,
                      UINT16 depth_or_layers, UINT16 mips, DXGI_FORMAT format, unsigned samples,
                      D3D12_RESOURCE_FLAGS flags)
{
   memset(desc, 0, sizeof(*desc));
   desc->Dimension = dimension;
   desc->Width = width;
   desc->Height = height;
   desc->DepthOrArraySize = depth_or_layers;
   desc->MipLevels = mips;
   desc->Format = format;
   desc->SampleDesc.Count = samples;
   desc->SampleDesc.Quality = 0;
   desc->Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
   desc->Flags = flags;
}

/* 缓冲的资源描述：一维、未知格式、行主序、一个样本 */
static void
d12p_tex_buffer_desc(D3D12_RESOURCE_DESC *desc, UINT64 bytes)
{
   memset(desc, 0, sizeof(*desc));
   desc->Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
   desc->Width = bytes;
   desc->Height = 1;
   desc->DepthOrArraySize = 1;
   desc->MipLevels = 1;
   desc->Format = DXGI_FORMAT_UNKNOWN;
   desc->SampleDesc.Count = 1;
   desc->Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
   desc->Flags = D3D12_RESOURCE_FLAG_NONE;
}

/* 一次分配信息：运行时拒绝描述时大小写成全 1，与 0 一样不是有效答案 */
static HRESULT
d12p_tex_alloc_info(ID3D12Device *dev, const D3D12_RESOURCE_DESC *desc, UINT64 *size, UINT64 *align)
{
   D3D12_RESOURCE_ALLOCATION_INFO info;

   memset(&info, 0, sizeof(info));
   ID3D12Device_GetResourceAllocationInfo(dev, &info, 0, 1, desc);
   *size = info.SizeInBytes;
   *align = info.Alignment;
   return (*size == 0ull || *size == 0xffffffffffffffffull) ? E_FAIL : S_OK;
}

/* 默认堆上的提交资源。纹理只能用 COMMON 开始，不能用上传堆或回读堆 */
static HRESULT
d12p_tex_committed(ID3D12Device *dev, const D3D12_RESOURCE_DESC *desc, ID3D12Resource **out)
{
   D3D12_HEAP_PROPERTIES props;

   memset(&props, 0, sizeof(props));
   props.Type = D3D12_HEAP_TYPE_DEFAULT;
   props.CreationNodeMask = 1;
   props.VisibleNodeMask = 1;
   return dev->lpVtbl->CreateCommittedResource(dev, &props, D3D12_HEAP_FLAG_NONE, desc, D3D12_RESOURCE_STATE_COMMON,
                                               NULL, &IID_ID3D12Resource, (void **)out);
}

/* 一个默认堆。对齐交给运行时；Flags 决定这个堆能放哪一类资源 */
static HRESULT
d12p_tex_heap(ID3D12Device *dev, UINT64 size, D3D12_HEAP_FLAGS flags, ID3D12Heap **out)
{
   D3D12_HEAP_DESC hdesc;

   memset(&hdesc, 0, sizeof(hdesc));
   hdesc.SizeInBytes = size;
   hdesc.Properties.Type = D3D12_HEAP_TYPE_DEFAULT;
   hdesc.Properties.CreationNodeMask = 1;
   hdesc.Properties.VisibleNodeMask = 1;
   hdesc.Alignment = 0;
   hdesc.Flags = flags;
   return dev->lpVtbl->CreateHeap(dev, &hdesc, &IID_ID3D12Heap, (void **)out);
}

/* 堆上的放置资源：偏移由调用方按各自的大小排好，纹理从 COMMON 开始 */
static HRESULT
d12p_tex_placed_resource(ID3D12Device *dev, ID3D12Heap *heap, UINT64 offset, const D3D12_RESOURCE_DESC *desc,
                         ID3D12Resource **out)
{
   return dev->lpVtbl->CreatePlacedResource(dev, heap, offset, desc, D3D12_RESOURCE_STATE_COMMON, NULL,
                                           &IID_ID3D12Resource, (void **)out);
}

/* 按 64 KiB 向上取整：三种纹理都是单采样，放置对齐是 64 KiB */
static UINT64
d12p_tex_round_up(UINT64 size)
{
   const UINT64 align = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;

   return (size + align - 1) / align * align;
}

/* tex_create 的一种描述。judge 为 1 时判建立成功；为 0 时只打印 hr */
typedef struct D12P_TEX_CREATECASE {
   const char *kind;
   D3D12_RESOURCE_DIMENSION dimension;
   UINT64 width;
   UINT height;
   UINT16 depth_or_layers;
   UINT16 mips;
   DXGI_FORMAT format;
   unsigned samples;
   D3D12_RESOURCE_FLAGS flags;
   int judge;
} D12P_TEX_CREATECASE;

static const D12P_TEX_CREATECASE d12p_tex_create_cases[] = {
   { "1d", D3D12_RESOURCE_DIMENSION_TEXTURE1D, 256, 1, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, 1, D3D12_RESOURCE_FLAG_NONE,
     1 },
   { "2d", D3D12_RESOURCE_DIMENSION_TEXTURE2D, 256, 256, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, 1,
     D3D12_RESOURCE_FLAG_NONE, 1 },
   { "2d_array", D3D12_RESOURCE_DIMENSION_TEXTURE2D, 256, 256, 4, 1, DXGI_FORMAT_R8G8B8A8_UNORM, 1,
     D3D12_RESOURCE_FLAG_NONE, 1 },
   { "3d", D3D12_RESOURCE_DIMENSION_TEXTURE3D, 32, 32, 32, 1, DXGI_FORMAT_R8G8B8A8_UNORM, 1,
     D3D12_RESOURCE_FLAG_NONE, 1 },
   { "cube", D3D12_RESOURCE_DIMENSION_TEXTURE2D, 256, 256, 6, 1, DXGI_FORMAT_R8G8B8A8_UNORM, 1,
     D3D12_RESOURCE_FLAG_NONE, 1 },
   /* 256×256 的完整 mip 链是 9 级 */
   { "mips9", D3D12_RESOURCE_DIMENSION_TEXTURE2D, 256, 256, 1, 9, DXGI_FORMAT_R8G8B8A8_UNORM, 1,
     D3D12_RESOURCE_FLAG_NONE, 1 },
   { "bc1", D3D12_RESOURCE_DIMENSION_TEXTURE2D, 256, 256, 1, 1, DXGI_FORMAT_BC1_UNORM, 1, D3D12_RESOURCE_FLAG_NONE,
     1 },
   { "d32", D3D12_RESOURCE_DIMENSION_TEXTURE2D, 256, 256, 1, 1, DXGI_FORMAT_D32_FLOAT, 1,
     D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL, 1 },
   { "d24s8", D3D12_RESOURCE_DIMENSION_TEXTURE2D, 256, 256, 1, 1, DXGI_FORMAT_D24_UNORM_S8_UINT, 1,
     D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL, 1 },
   /* 三个大尺寸只打印 hr：16384×16384 是二维的上限，2048³ 是三维的上限，
    * 分配的大小可能超出设备能给的显存 */
   { "large_2d_rgba8", D3D12_RESOURCE_DIMENSION_TEXTURE2D, 16384, 16384, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, 1,
     D3D12_RESOURCE_FLAG_NONE, 0 },
   { "large_2d_rgba32f", D3D12_RESOURCE_DIMENSION_TEXTURE2D, 16384, 16384, 1, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 1,
     D3D12_RESOURCE_FLAG_NONE, 0 },
   { "large_3d_r8", D3D12_RESOURCE_DIMENSION_TEXTURE3D, 2048, 2048, 2048, 1, DXGI_FORMAT_R8_UNORM, 1,
     D3D12_RESOURCE_FLAG_NONE, 0 },
};

/* GetCopyableFootprints 的一例。第一行打首个子资源的行距与行数，末行打总字节数；
 * 两例合起来覆盖单 mip 与整条 mip 链。这个入口没有返回值。 */
static void
d12p_tex_footprints(unsigned idx, ID3D12Device *dev, const char *name, const D3D12_RESOURCE_DESC *desc, unsigned mips)
{
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT layouts[16];
   UINT rows[16];
   UINT64 row_sizes[16];
   UINT64 total = 0;
   const unsigned n = mips < 16u ? mips : 16u;

   memset(layouts, 0, sizeof(layouts));
   memset(rows, 0, sizeof(rows));
   memset(row_sizes, 0, sizeof(row_sizes));
   dev->lpVtbl->GetCopyableFootprints(dev, desc, 0, n, 0, layouts, rows, row_sizes, &total);
   printf("D12P-TEX a%u test=tex_create footprints=%s subres=%u first_row_pitch=%u first_rows=%u "
          "last_offset=%llu last_row_pitch=%u last_rows=%u total=%llu\n",
          idx, name, n, layouts[0].Footprint.RowPitch, rows[0], (unsigned long long)layouts[n - 1].Offset,
          layouts[n - 1].Footprint.RowPitch, rows[n - 1], (unsigned long long)total);
}

/* tex_create：九种提交纹理判建立成功，三个大尺寸只打印 hr，另打印两例拷贝布局 */
static void
d12p_tex_create(unsigned idx, ID3D12Device *dev)
{
   char why[320] = "";
   int ok = 1;
   const unsigned n = (unsigned)(sizeof(d12p_tex_create_cases) / sizeof(d12p_tex_create_cases[0]));

   for (unsigned i = 0; i < n; i++) {
      const D12P_TEX_CREATECASE *c = &d12p_tex_create_cases[i];
      D3D12_RESOURCE_DESC desc;
      ID3D12Resource *res = NULL;

      d12p_tex_texture_desc(&desc, c->dimension, c->width, c->height, c->depth_or_layers, c->mips, c->format,
                            c->samples, c->flags);
      const HRESULT hr = d12p_tex_committed(dev, &desc, &res);
      printf("D12P-TEX a%u test=tex_create kind=%s format=%s width=%llu height=%u depth=%u mips=%u samples=%u "
             "judged=%u hr=0x%08lx\n",
             idx, c->kind, d12p_tex_format_name(c->format), (unsigned long long)c->width, c->height,
             c->depth_or_layers, c->mips, c->samples, (unsigned)c->judge, (unsigned long)hr);
      if (c->judge && (!SUCCEEDED(hr) || res == NULL)) {
         ok = 0;
         if (why[0] == '\0')
            snprintf(why, sizeof(why), "kind=%s hr=0x%08lx", c->kind, (unsigned long)hr);
      }
      if (res != NULL)
         res->lpVtbl->Release(res);
   }

   /* 单 mip 与 9 级 mip 链各一次，只是把运行时算出的拷贝布局打印出来 */
   {
      D3D12_RESOURCE_DESC desc;

      d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, 256, 256, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, 1,
                            D3D12_RESOURCE_FLAG_NONE);
      d12p_tex_footprints(idx, dev, "2d_rgba8_256_1mip", &desc, 1);
      d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, 256, 256, 1, 9, DXGI_FORMAT_R8G8B8A8_UNORM, 1,
                            D3D12_RESOURCE_FLAG_NONE);
      d12p_tex_footprints(idx, dev, "2d_rgba8_256_9mip", &desc, 9);
   }

   d12p_test("tex_create", ok, ok ? "" : why);
}

/* tex_placed：按 ResourceHeapTier 决定堆的划分。层级 2 的堆能同时放缓冲与两种纹理，
 * 用一个堆；层级 1 的堆只能放一类，缓冲、普通纹理与渲染目标纹理各用一个堆。
 * 同一偏移再放一张普通纹理：两张纹理互相重叠，两张都必须建出。 */
static void
d12p_tex_placed(unsigned idx, ID3D12Device *dev)
{
   D3D12_FEATURE_DATA_D3D12_OPTIONS opts;
   D3D12_RESOURCE_DESC bdesc, tdesc, rdesc;
   ID3D12Heap *heaps[3] = { NULL, NULL, NULL };
   ID3D12Resource *res[4] = { NULL, NULL, NULL, NULL };
   UINT64 bs = 0, ba = 0, ts = 0, ta = 0, rs = 0, ra = 0;
   UINT64 off_t, off_r, total;
   char why[320] = "";
   int ok = 1;

   memset(&opts, 0, sizeof(opts));
   const HRESULT ohr =
       dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS, &opts, (UINT)sizeof(opts));
   printf("D12P-TEX a%u test=tex_placed opts_hr=0x%08lx tier=%u\n", idx, (unsigned long)ohr,
          SUCCEEDED(ohr) ? (unsigned)opts.ResourceHeapTier : 0u);
   if (!SUCCEEDED(ohr) || opts.ResourceHeapTier < D3D12_RESOURCE_HEAP_TIER_1) {
      d12p_test("tex_placed", 0, "D3D12_FEATURE_D3D12_OPTIONS query failed");
      return;
   }

   d12p_tex_buffer_desc(&bdesc, D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT);
   d12p_tex_texture_desc(&tdesc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, 256, 256, 1, 1, DXGI_FORMAT_R8_UNORM, 1,
                         D3D12_RESOURCE_FLAG_NONE);
   d12p_tex_texture_desc(&rdesc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, 256, 256, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, 1,
                         D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);

   if (FAILED(d12p_tex_alloc_info(dev, &bdesc, &bs, &ba)) || FAILED(d12p_tex_alloc_info(dev, &tdesc, &ts, &ta)) ||
       FAILED(d12p_tex_alloc_info(dev, &rdesc, &rs, &ra)) || ba != D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT ||
       ta != D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT || ra != D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT) {
      snprintf(why, sizeof(why), "alloc buffer=%llu/%llu texture=%llu/%llu rt=%llu/%llu", (unsigned long long)bs,
               (unsigned long long)ba, (unsigned long long)ts, (unsigned long long)ta, (unsigned long long)rs,
               (unsigned long long)ra);
      d12p_test("tex_placed", 0, why);
      return;
   }

   off_t = d12p_tex_round_up(bs);
   off_r = off_t + d12p_tex_round_up(ts);
   total = off_r + d12p_tex_round_up(rs);

   if (opts.ResourceHeapTier == D3D12_RESOURCE_HEAP_TIER_2) {
      heaps[0] = NULL;
      const HRESULT hhr = d12p_tex_heap(dev, total, D3D12_HEAP_FLAG_ALLOW_ALL_BUFFERS_AND_TEXTURES, &heaps[0]);
      printf("D12P-TEX a%u test=tex_placed heap=all flags=0x%x size=%llu hr=0x%08lx\n", idx,
             (unsigned)D3D12_HEAP_FLAG_ALLOW_ALL_BUFFERS_AND_TEXTURES, (unsigned long long)total, (unsigned long)hhr);
      if (FAILED(hhr) || heaps[0] == NULL) {
         ok = 0;
         snprintf(why, sizeof(why), "heap=all size=%llu hr=0x%08lx", (unsigned long long)total, (unsigned long)hhr);
      } else {
         const UINT64 offsets[4] = { 0, off_t, off_r, off_t };
         const D3D12_RESOURCE_DESC *descs[4] = { &bdesc, &tdesc, &rdesc, &tdesc };
         const char *names[4] = { "buffer", "texture", "rt_texture", "alias_texture" };

         for (unsigned i = 0; i < 4; i++) {
            const HRESULT chr = d12p_tex_placed_resource(dev, heaps[0], offsets[i], descs[i], &res[i]);
            printf("D12P-TEX a%u test=tex_placed kind=%s heap=all offset=%llu hr=0x%08lx\n", idx, names[i],
                   (unsigned long long)offsets[i], (unsigned long)chr);
            if (FAILED(chr) || res[i] == NULL) {
               ok = 0;
               if (why[0] == '\0')
                  snprintf(why, sizeof(why), "kind=%s offset=%llu hr=0x%08lx", names[i],
                           (unsigned long long)offsets[i], (unsigned long)chr);
            }
         }
      }
   } else {
      const D3D12_HEAP_FLAGS flags[3] = { D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS,
                                         D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES,
                                         D3D12_HEAP_FLAG_ALLOW_ONLY_RT_DS_TEXTURES };
      const UINT64 sizes[3] = { d12p_tex_round_up(bs), d12p_tex_round_up(ts), d12p_tex_round_up(rs) };
      const char *hnames[3] = { "buffers", "non_rt_ds", "rt_ds" };

      for (unsigned i = 0; i < 3; i++) {
         const HRESULT hhr = d12p_tex_heap(dev, sizes[i], flags[i], &heaps[i]);
         printf("D12P-TEX a%u test=tex_placed heap=%s flags=0x%x size=%llu hr=0x%08lx\n", idx, hnames[i],
                (unsigned)flags[i], (unsigned long long)sizes[i], (unsigned long)hhr);
         if (FAILED(hhr) || heaps[i] == NULL) {
            ok = 0;
            if (why[0] == '\0')
               snprintf(why, sizeof(why), "heap=%s size=%llu hr=0x%08lx", hnames[i], (unsigned long long)sizes[i],
                        (unsigned long)hhr);
         }
      }
      /* 只在堆建出时放置：缓冲进 BUFFERS 堆，普通纹理与别名纹理进 NON_RT_DS 堆的
       * 同一偏移，渲染目标纹理进 RT_DS 堆 */
      if (ok) {
         const unsigned hindex[4] = { 0, 1, 2, 1 };
         const UINT64 offsets[4] = { 0, 0, 0, 0 };
         const D3D12_RESOURCE_DESC *descs[4] = { &bdesc, &tdesc, &rdesc, &tdesc };
         const char *names[4] = { "buffer", "texture", "rt_texture", "alias_texture" };

         for (unsigned i = 0; i < 4; i++) {
            const HRESULT chr = d12p_tex_placed_resource(dev, heaps[hindex[i]], offsets[i], descs[i], &res[i]);
            printf("D12P-TEX a%u test=tex_placed kind=%s heap=%s offset=%llu hr=0x%08lx\n", idx, names[i],
                   hnames[hindex[i]], (unsigned long long)offsets[i], (unsigned long)chr);
            if (FAILED(chr) || res[i] == NULL) {
               ok = 0;
               if (why[0] == '\0')
                  snprintf(why, sizeof(why), "kind=%s offset=%llu hr=0x%08lx", names[i],
                           (unsigned long long)offsets[i], (unsigned long)chr);
            }
         }
      }
   }

   for (unsigned i = 0; i < 4; i++)
      if (res[i] != NULL)
         res[i]->lpVtbl->Release(res[i]);
   for (unsigned i = 0; i < 3; i++)
      if (heaps[i] != NULL)
         heaps[i]->lpVtbl->Release(heaps[i]);
   d12p_test("tex_placed", ok, ok ? "" : why);
}

/* tex_msaa：4 与 8 采样的渲染目标纹理须建出。2 与 16 采样先查质量档：
 * 回答 0 时建立须失败，回答非 0 时须成功；质量档查询失败时无从判断，记失败。 */
static void
d12p_tex_msaa(unsigned idx, ID3D12Device *dev)
{
   static const unsigned counts[4] = { 2, 4, 8, 16 };
   char why[320] = "";
   int ok = 1;

   for (unsigned i = 0; i < 4; i++) {
      const unsigned count = counts[i];
      D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS ms;
      D3D12_RESOURCE_DESC desc;
      ID3D12Resource *res = NULL;
      int expect_create;
      HRESULT qhr, chr;

      memset(&ms, 0, sizeof(ms));
      ms.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
      ms.SampleCount = count;
      ms.Flags = D3D12_MULTISAMPLE_QUALITY_LEVELS_FLAG_NONE;
      qhr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS, &ms, (UINT)sizeof(ms));

      d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, 256, 256, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM,
                            count, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
      chr = d12p_tex_committed(dev, &desc, &res);
      printf("D12P-TEX a%u test=tex_msaa count=%u quality_hr=0x%08lx", idx, count, (unsigned long)qhr);
      if (SUCCEEDED(qhr))
         printf(" quality=%u", ms.NumQualityLevels);
      printf(" create_hr=0x%08lx\n", (unsigned long)chr);

      if (count == 4u || count == 8u) {
         /* 两个标准采样档：质量档只打印，判定只看建立 */
         expect_create = 1;
         if (!SUCCEEDED(chr) || res == NULL) {
            ok = 0;
            if (why[0] == '\0')
               snprintf(why, sizeof(why), "count=%u create_hr=0x%08lx", count, (unsigned long)chr);
         }
      } else if (!SUCCEEDED(qhr)) {
         ok = 0;
         if (why[0] == '\0')
            snprintf(why, sizeof(why), "count=%u quality_hr=0x%08lx", count, (unsigned long)qhr);
      } else {
         expect_create = (ms.NumQualityLevels != 0u);
         if (SUCCEEDED(chr) != expect_create || (expect_create && res == NULL)) {
            ok = 0;
            if (why[0] == '\0')
               snprintf(why, sizeof(why), "count=%u quality=%u create_hr=0x%08lx", count, ms.NumQualityLevels,
                        (unsigned long)chr);
         }
      }

      if (res != NULL)
         res->lpVtbl->Release(res);
   }

   d12p_test("tex_msaa", ok, ok ? "" : why);
}

/*
 * ---- tex_cpu：CPU 读写纹理 --------------------------------------------------
 * 自定义 L0 堆只在 UMA 架构上可用：CPU 页属性与内存池 L0 要求显存与系统内存在同一
 * 地址空间。架构查询失败或不是 UMA 时无从建这种堆，打一行 SKIP，不计入判定。
 * 纹理是 256×256 的二维纹理，描述用未知布局：运行时对 CPU 可见堆上的纹理自行安排
 * 线性布局。行主序（ROW_MAJOR）的描述 WARP 在放置时拒绝（E_INVALIDARG），因此不用。
 */

/* 一种页面属性的自定义 L0 堆，只放非渲染目标、非深度模板的纹理 */
static HRESULT
d12p_tex_cpu_heap(ID3D12Device *dev, UINT64 size, UINT64 alignment, D3D12_CPU_PAGE_PROPERTY page,
                  ID3D12Heap **out)
{
   D3D12_HEAP_DESC hdesc;

   memset(&hdesc, 0, sizeof(hdesc));
   hdesc.SizeInBytes = size;
   hdesc.Properties.Type = D3D12_HEAP_TYPE_CUSTOM;
   hdesc.Properties.CPUPageProperty = page;
   hdesc.Properties.MemoryPoolPreference = D3D12_MEMORY_POOL_L0;
   hdesc.Properties.CreationNodeMask = 1;
   hdesc.Properties.VisibleNodeMask = 1;
   hdesc.Alignment = alignment;
   hdesc.Flags = D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES;
   return dev->lpVtbl->CreateHeap(dev, &hdesc, &IID_ID3D12Heap, (void **)out);
}

/* tex_cpu：两种页面属性的自定义 L0 堆上各建一张 256×256 的纹理，写递增图样再读回
 * 逐字节比对。不是 UMA 架构时打 SKIP。返回时判定一行。 */
static void
d12p_tex_cpu(unsigned idx, ID3D12Device *dev)
{
   static const struct { const char *name; D3D12_CPU_PAGE_PROPERTY page; } pages[2] = {
      { "write_back", D3D12_CPU_PAGE_PROPERTY_WRITE_BACK },
      { "write_combine", D3D12_CPU_PAGE_PROPERTY_WRITE_COMBINE },
   };
   D3D12_FEATURE_DATA_ARCHITECTURE arch;
   D3D12_RESOURCE_DESC tdesc;
   D3D12_RESOURCE_ALLOCATION_INFO info;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout;
   UINT rows[1];
   UINT64 row_bytes[1];
   UINT64 total, pitch, plane;
   char why[320] = "";
   int ok = 1;

   memset(&arch, 0, sizeof(arch));
   arch.NodeIndex = 0;
   const HRESULT ahr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_ARCHITECTURE, &arch, (UINT)sizeof(arch));
   printf("D12P-TEX a%u test=tex_cpu arch_hr=0x%08lx uma=%u\n", idx, (unsigned long)ahr,
          (SUCCEEDED(ahr) && arch.UMA) ? 1u : 0u);
   if (!SUCCEEDED(ahr)) {
      printf("TEST tex_cpu    SKIP a%u arch_hr=0x%08lx\n", idx, (unsigned long)ahr);
      return;
   }
   if (!arch.UMA) {
      printf("TEST tex_cpu    SKIP a%u uma=0\n", idx);
      return;
   }

   d12p_tex_texture_desc(&tdesc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, 256, 256, 1, 1,
                         DXGI_FORMAT_R8G8B8A8_UNORM, 1, D3D12_RESOURCE_FLAG_NONE);
   tdesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;

   memset(&info, 0, sizeof(info));
   ID3D12Device_GetResourceAllocationInfo(dev, &info, 0, 1, &tdesc);
   memset(&layout, 0, sizeof(layout));
   rows[0] = 0;
   row_bytes[0] = 0ull;
   total = 0ull;
   dev->lpVtbl->GetCopyableFootprints(dev, &tdesc, 0, 1, 0, &layout, rows, row_bytes, &total);
   pitch = layout.Footprint.RowPitch;
   plane = pitch * rows[0];
   printf("D12P-TEX a%u test=tex_cpu size=%llu align=%llu row_pitch=%llu rows=%u row_bytes=%llu plane=%llu\n", idx,
          (unsigned long long)info.SizeInBytes, (unsigned long long)info.Alignment, (unsigned long long)pitch,
          rows[0], (unsigned long long)row_bytes[0], (unsigned long long)plane);

   /* 分配信息无效时堆与资源都建不出，下面按 hr 记失败 */
   if (info.SizeInBytes == 0ull || info.SizeInBytes == 0xffffffffffffffffull || info.Alignment == 0ull) {
      ok = 0;
      snprintf(why, sizeof(why), "size=%llu align=%llu", (unsigned long long)info.SizeInBytes,
               (unsigned long long)info.Alignment);
   }

   for (unsigned p = 0; p < 2u; p++) {
      ID3D12Heap *heap = NULL;
      ID3D12Resource *res = NULL;
      unsigned char *src = NULL, *dst = NULL;
      HRESULT hhr = E_FAIL, chr = E_FAIL, whr = E_FAIL, rhr = E_FAIL;
      UINT64 bad = 0ull;

      if (info.SizeInBytes != 0ull && info.SizeInBytes != 0xffffffffffffffffull && info.Alignment != 0ull)
         hhr = d12p_tex_cpu_heap(dev, info.SizeInBytes, info.Alignment, pages[p].page, &heap);
      if (SUCCEEDED(hhr) && heap != NULL)
         chr = d12p_tex_placed_resource(dev, heap, 0, &tdesc, &res);
      if (res != NULL && plane > 0ull) {
         src = (unsigned char *)calloc(1, (size_t)plane);
         dst = (unsigned char *)calloc(1, (size_t)plane);
      }
      if (src != NULL && dst != NULL) {
         /* 递增图样按行填满每行的字节数；行距的填充字节在源与目标里都留 0，
          * 读回后只比对每行的有效字节 */
         for (UINT r = 0; r < rows[0]; r++) {
            unsigned char *row = src + (UINT64)r * pitch;
            for (UINT c = 0; c < (UINT)row_bytes[0]; c++)
               row[c] = (unsigned char)(((UINT64)r * row_bytes[0] + c) & 0xffull);
         }
         whr = res->lpVtbl->WriteToSubresource(res, 0, NULL, src, (UINT)pitch, (UINT)plane);
         rhr = res->lpVtbl->ReadFromSubresource(res, dst, (UINT)pitch, (UINT)plane, 0, NULL);
         if (SUCCEEDED(whr) && SUCCEEDED(rhr)) {
            for (UINT r = 0; r < rows[0]; r++) {
               const unsigned char *a = src + (UINT64)r * pitch;
               const unsigned char *b = dst + (UINT64)r * pitch;
               for (UINT c = 0; c < (UINT)row_bytes[0]; c++)
                  if (a[c] != b[c])
                     bad++;
            }
         }
      }
      printf("D12P-TEX a%u test=tex_cpu page=%s heap_hr=0x%08lx create_hr=0x%08lx write_hr=0x%08lx "
             "read_hr=0x%08lx mismatch=%llu\n",
             idx, pages[p].name, (unsigned long)hhr, (unsigned long)chr, (unsigned long)whr, (unsigned long)rhr,
             (unsigned long long)bad);

      if (FAILED(hhr) || FAILED(chr) || FAILED(whr) || FAILED(rhr) || bad != 0ull) {
         ok = 0;
         if (why[0] == '\0')
            snprintf(why, sizeof(why), "page=%s heap_hr=0x%08lx create_hr=0x%08lx write_hr=0x%08lx "
                                      "read_hr=0x%08lx mismatch=%llu",
                     pages[p].name, (unsigned long)hhr, (unsigned long)chr, (unsigned long)whr, (unsigned long)rhr,
                     (unsigned long long)bad);
      }
      free(src);
      free(dst);
      if (res != NULL)
         res->lpVtbl->Release(res);
      if (heap != NULL)
         heap->lpVtbl->Release(heap);
   }

   d12p_test("tex_cpu", ok, ok ? "" : why);
}

/*
 * ---- tex_cpu_shapes：多子资源纹理的 CPU 读写 --------------------------------
 * 与 tex_cpu 同一种自定义 L0 堆，纹理换成二维 3 级 mip、二维数组 2 层、三维与一维
 * 四种形状，覆盖运行时按子资源换算地址的几种情形：mip 的偏移、层的偏移、三维的
 * 片距与只有一行的一维。先把每个子资源都写完再逐个读回：子资源之间的地址有重叠时，
 * 后写的子资源会覆盖先写的，读回即可看出。
 */

/* 每张纹理最多 3 个子资源（二维 3 级 mip） */
#define D12P_TEX_SHAPE_MAXSUB 3u

/* 一个子资源的图样：按列、行、片与子资源编号区分。行与片各错开不同的步长，行距或
 * 片距差一处时读回不一致；子资源编号也进图样，两个子资源落在同一地址时可以看出。 */
static unsigned char
d12p_tex_shape_byte(UINT sub, UINT z, UINT r, UINT c)
{
   return (unsigned char)((c + r * 3u + z * 29u + sub * 91u) & 0xffu);
}

/* 一种形状在一种页面属性的堆上：建堆、放纹理、逐子资源写入再逐子资源读回比对，
 * 打一行结果。返回 1 = 各步成功且各子资源 mismatch 为 0；why 写第一处失败。 */
static int
d12p_tex_cpu_shape(unsigned idx, ID3D12Device *dev, const char *shape, const D3D12_RESOURCE_DESC *tdesc,
                   const char *page_name, D3D12_CPU_PAGE_PROPERTY page, char *why, size_t why_size)
{
   D3D12_RESOURCE_ALLOCATION_INFO info;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp[D12P_TEX_SHAPE_MAXSUB];
   UINT rows[D12P_TEX_SHAPE_MAXSUB];
   UINT64 row_bytes[D12P_TEX_SHAPE_MAXSUB];
   UINT64 bad[D12P_TEX_SHAPE_MAXSUB];
   unsigned char *src[D12P_TEX_SHAPE_MAXSUB];
   ID3D12Heap *heap = NULL;
   ID3D12Resource *res = NULL;
   HRESULT hhr = E_FAIL, chr = E_FAIL, whr = E_FAIL, rhr = E_FAIL;
   UINT64 total = 0ull;
   UINT nsub, s;
   char bads[96];
   size_t used = 0;
   int ok;

   nsub = (UINT)tdesc->MipLevels *
          (tdesc->Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE3D ? 1u : (UINT)tdesc->DepthOrArraySize);
   if (nsub > D12P_TEX_SHAPE_MAXSUB)
      nsub = D12P_TEX_SHAPE_MAXSUB;
   memset(&info, 0, sizeof(info));
   ID3D12Device_GetResourceAllocationInfo(dev, &info, 0, 1, tdesc);
   memset(fp, 0, sizeof(fp));
   memset(rows, 0, sizeof(rows));
   memset(row_bytes, 0, sizeof(row_bytes));
   memset(src, 0, sizeof(src));
   for (s = 0; s < D12P_TEX_SHAPE_MAXSUB; s++)
      bad[s] = 0ull;
   dev->lpVtbl->GetCopyableFootprints(dev, tdesc, 0, nsub, 0, fp, rows, row_bytes, &total);

   if (info.SizeInBytes != 0ull && info.SizeInBytes != 0xffffffffffffffffull && info.Alignment != 0ull)
      hhr = d12p_tex_cpu_heap(dev, info.SizeInBytes, info.Alignment, page, &heap);
   if (SUCCEEDED(hhr) && heap != NULL)
      chr = d12p_tex_placed_resource(dev, heap, 0, tdesc, &res);

   if (res != NULL) {
      /* 写入：子资源 s 的源数据按 GetCopyableFootprints 的行距与片距排，行距的填充
       * 字节留 0 */
      whr = S_OK;
      for (s = 0; s < nsub && SUCCEEDED(whr); s++) {
         const UINT64 pitch = fp[s].Footprint.RowPitch;
         const UINT64 slice = pitch * rows[s];
         const UINT depth = fp[s].Footprint.Depth;

         src[s] = slice > 0ull ? (unsigned char *)calloc(depth, (size_t)slice) : NULL;
         if (src[s] == NULL) {
            whr = E_OUTOFMEMORY;
            break;
         }
         for (UINT z = 0; z < depth; z++)
            for (UINT r = 0; r < rows[s]; r++)
               for (UINT c = 0; c < (UINT)row_bytes[s]; c++)
                  src[s][z * slice + (UINT64)r * pitch + c] = d12p_tex_shape_byte(s, z, r, c);
         whr = res->lpVtbl->WriteToSubresource(res, s, NULL, src[s], (UINT)pitch, (UINT)slice);
      }
      /* 读回：全部写完再逐个读，比对每行的有效字节 */
      if (SUCCEEDED(whr)) {
         rhr = S_OK;
         for (s = 0; s < nsub && SUCCEEDED(rhr); s++) {
            const UINT64 pitch = fp[s].Footprint.RowPitch;
            const UINT64 slice = pitch * rows[s];
            const UINT depth = fp[s].Footprint.Depth;
            unsigned char *dst = (unsigned char *)calloc(depth, (size_t)slice);

            if (dst == NULL) {
               rhr = E_OUTOFMEMORY;
               break;
            }
            rhr = res->lpVtbl->ReadFromSubresource(res, dst, (UINT)pitch, (UINT)slice, s, NULL);
            if (SUCCEEDED(rhr)) {
               for (UINT z = 0; z < depth; z++)
                  for (UINT r = 0; r < rows[s]; r++)
                     for (UINT c = 0; c < (UINT)row_bytes[s]; c++) {
                        const UINT64 at = z * slice + (UINT64)r * pitch + c;
                        if (src[s][at] != dst[at])
                           bad[s]++;
                     }
            }
            free(dst);
         }
      }
   }

   bads[0] = '\0';
   for (s = 0; s < nsub && used < sizeof(bads); s++) {
      const int n = snprintf(bads + used, sizeof(bads) - used, "%s%llu", s == 0 ? "" : ",",
                             (unsigned long long)bad[s]);
      if (n < 0)
         break;
      used += (size_t)n;
   }
   printf("D12P-TEX a%u test=tex_cpu_shapes page=%s shape=%s size=%llu align=%llu subresources=%u "
          "heap_hr=0x%08lx create_hr=0x%08lx write_hr=0x%08lx read_hr=0x%08lx mismatch=[%s]\n",
          idx, page_name, shape, (unsigned long long)info.SizeInBytes, (unsigned long long)info.Alignment, nsub,
          (unsigned long)hhr, (unsigned long)chr, (unsigned long)whr, (unsigned long)rhr, bads);

   ok = SUCCEEDED(hhr) && SUCCEEDED(chr) && SUCCEEDED(whr) && SUCCEEDED(rhr);
   for (s = 0; s < nsub; s++)
      if (bad[s] != 0ull)
         ok = 0;
   if (!ok && why[0] == '\0')
      snprintf(why, why_size, "page=%s shape=%s heap_hr=0x%08lx create_hr=0x%08lx write_hr=0x%08lx "
                              "read_hr=0x%08lx mismatch=[%s]",
               page_name, shape, (unsigned long)hhr, (unsigned long)chr, (unsigned long)whr, (unsigned long)rhr,
               bads);

   for (s = 0; s < D12P_TEX_SHAPE_MAXSUB; s++)
      free(src[s]);
   if (res != NULL)
      res->lpVtbl->Release(res);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   return ok;
}

/* tex_cpu_shapes：两种页面属性的自定义 L0 堆上各建四种形状的 R8G8B8A8_UNORM 纹理，
 * 逐子资源写入再读回比对。不是 UMA 架构时打 SKIP。返回时判定一行。 */
static void
d12p_tex_cpu_shapes(unsigned idx, ID3D12Device *dev)
{
   static const struct { const char *name; D3D12_CPU_PAGE_PROPERTY page; } pages[2] = {
      { "write_back", D3D12_CPU_PAGE_PROPERTY_WRITE_BACK },
      { "write_combine", D3D12_CPU_PAGE_PROPERTY_WRITE_COMBINE },
   };
   static const struct {
      const char *name;
      D3D12_RESOURCE_DIMENSION dimension;
      UINT64 width;
      UINT height;
      UINT16 depth_or_layers;
      UINT16 mips;
   } shapes[4] = {
      { "mip2d_64x64_m3", D3D12_RESOURCE_DIMENSION_TEXTURE2D, 64, 64, 1, 3 },
      { "array2d_64x64_l2", D3D12_RESOURCE_DIMENSION_TEXTURE2D, 64, 64, 2, 1 },
      { "tex3d_32x32x8", D3D12_RESOURCE_DIMENSION_TEXTURE3D, 32, 32, 8, 1 },
      { "tex1d_256", D3D12_RESOURCE_DIMENSION_TEXTURE1D, 256, 1, 1, 1 },
   };
   D3D12_FEATURE_DATA_ARCHITECTURE arch;
   char why[320] = "";
   int ok = 1;

   memset(&arch, 0, sizeof(arch));
   arch.NodeIndex = 0;
   const HRESULT ahr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_ARCHITECTURE, &arch, (UINT)sizeof(arch));
   if (!SUCCEEDED(ahr)) {
      printf("TEST tex_cpu_shapes SKIP a%u arch_hr=0x%08lx\n", idx, (unsigned long)ahr);
      return;
   }
   if (!arch.UMA) {
      printf("TEST tex_cpu_shapes SKIP a%u uma=0\n", idx);
      return;
   }

   for (unsigned p = 0; p < 2u; p++) {
      for (unsigned k = 0; k < 4u; k++) {
         D3D12_RESOURCE_DESC tdesc;

         d12p_tex_texture_desc(&tdesc, shapes[k].dimension, shapes[k].width, shapes[k].height,
                               shapes[k].depth_or_layers, shapes[k].mips, DXGI_FORMAT_R8G8B8A8_UNORM, 1,
                               D3D12_RESOURCE_FLAG_NONE);
         if (!d12p_tex_cpu_shape(idx, dev, shapes[k].name, &tdesc, pages[p].name, pages[p].page, why,
                                 sizeof(why)))
            ok = 0;
      }
   }

   d12p_test("tex_cpu_shapes", ok, ok ? "" : why);
}

/*
 * ---- tex_loop：带 mip 链的纹理的建拆循环 ----------------------------------
 * 1024×1024 的 R8G8B8A8_UNORM 带完整 11 级 mip 链：提交纹理建在默认堆上，放置纹理
 * 建在一个 ALLOW_ONLY_NON_RT_DS_TEXTURES 的默认堆上。两种各建拆 200 次。循环前先
 * 各建拆一次预热，句柄数与私有字节数取自预热之后：第一次建会装载模块并填运行时
 * 缓存，计入差值会被读成增长。次数与两个差值只打印，不判定。
 */
static void
d12p_tex_loop(unsigned idx, ID3D12Device *dev)
{
   const unsigned n = 200;
   D3D12_RESOURCE_DESC tdesc;
   D3D12_RESOURCE_ALLOCATION_INFO info;
   ID3D12Heap *heap = NULL;
   unsigned ok_committed = 0, ok_placed = 0;
   unsigned handles0, handles1;
   unsigned long long priv0, priv1;
   HRESULT heap_hr = E_FAIL;

   d12p_tex_texture_desc(&tdesc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, 1024, 1024, 1, 11,
                         DXGI_FORMAT_R8G8B8A8_UNORM, 1, D3D12_RESOURCE_FLAG_NONE);
   memset(&info, 0, sizeof(info));
   ID3D12Device_GetResourceAllocationInfo(dev, &info, 0, 1, &tdesc);
   if (info.SizeInBytes != 0ull && info.SizeInBytes != 0xffffffffffffffffull)
      heap_hr = d12p_tex_heap(dev, info.SizeInBytes, D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES, &heap);

   /* 预热：两种各建拆一次，之后开始量进程用量 */
   {
      ID3D12Resource *res = NULL;

      d12p_tex_committed(dev, &tdesc, &res);
      if (res != NULL)
         res->lpVtbl->Release(res);
      res = NULL;
      if (heap != NULL)
         d12p_tex_placed_resource(dev, heap, 0, &tdesc, &res);
      if (res != NULL)
         res->lpVtbl->Release(res);
   }
   d12p_proc_usage(&handles0, &priv0);

   for (unsigned i = 0; i < n; i++) {
      ID3D12Resource *res = NULL;

      const HRESULT chr = d12p_tex_committed(dev, &tdesc, &res);
      if (SUCCEEDED(chr) && res != NULL)
         ok_committed++;
      if (res != NULL)
         res->lpVtbl->Release(res);
      res = NULL;
      if (heap != NULL && SUCCEEDED(d12p_tex_placed_resource(dev, heap, 0, &tdesc, &res)) && res != NULL)
         ok_placed++;
      if (res != NULL)
         res->lpVtbl->Release(res);
   }
   d12p_proc_usage(&handles1, &priv1);

   printf("D12P-TEX a%u test=tex_loop n=%u committed=%u placed=%u heap_hr=0x%08lx size=%llu align=%llu "
          "handles=%u->%u private_bytes=%llu->%llu\n",
          idx, n, ok_committed, ok_placed, (unsigned long)heap_hr, (unsigned long long)info.SizeInBytes,
          (unsigned long long)info.Alignment, handles0, handles1, priv0, priv1);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
}

/*
 * ---- tex_views 与 tex_sampler：纹理视图与采样器 -----------------------------
 * 两个子测试只建资源、描述符堆、描述符与根签名，不发命令、不绘制。写描述符的
 * 入口不返回值：参数不被接受时运行时移除设备，因此每次写完核对
 * GetDeviceRemovedReason。描述符的格式、维度与子范围都打印出来。
 */

/* tex_views 的纹理资源：与 tex_create 的判定描述同尺寸，按视图需要带渲染目标、
 * 深度模板或无序访问标志。 */
typedef struct D12P_TEX_VIEWRES {
   const char *kind;
   D3D12_RESOURCE_DIMENSION dimension;
   UINT64 width;
   UINT height;
   UINT16 depth_or_layers;
   UINT16 mips;
   DXGI_FORMAT format;
   D3D12_RESOURCE_FLAGS flags;
} D12P_TEX_VIEWRES;

enum {
   D12P_TEX_RES_1D,
   D12P_TEX_RES_2D,
   D12P_TEX_RES_2D_ARRAY,
   D12P_TEX_RES_3D,
   D12P_TEX_RES_CUBE,
   D12P_TEX_RES_MIPS,
   D12P_TEX_RES_BC1,
   D12P_TEX_RES_D32,
   D12P_TEX_RES_D24S8,
   D12P_TEX_RES_UAV2D,
   D12P_TEX_RES_COUNT,
};

static const D12P_TEX_VIEWRES d12p_tex_view_resources[D12P_TEX_RES_COUNT] = {
   { "1d", D3D12_RESOURCE_DIMENSION_TEXTURE1D, 256, 1, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM,
     D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET },
   { "2d", D3D12_RESOURCE_DIMENSION_TEXTURE2D, 256, 256, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM,
     D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET },
   { "2d_array", D3D12_RESOURCE_DIMENSION_TEXTURE2D, 256, 256, 4, 1, DXGI_FORMAT_R8G8B8A8_UNORM,
     D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET },
   { "3d", D3D12_RESOURCE_DIMENSION_TEXTURE3D, 32, 32, 32, 1, DXGI_FORMAT_R8G8B8A8_UNORM,
     D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET },
   { "cube", D3D12_RESOURCE_DIMENSION_TEXTURE2D, 256, 256, 6, 1, DXGI_FORMAT_R8G8B8A8_UNORM,
     D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET },
   { "mips9", D3D12_RESOURCE_DIMENSION_TEXTURE2D, 256, 256, 1, 9, DXGI_FORMAT_R8G8B8A8_UNORM,
     D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET },
   { "bc1", D3D12_RESOURCE_DIMENSION_TEXTURE2D, 256, 256, 1, 1, DXGI_FORMAT_BC1_UNORM, D3D12_RESOURCE_FLAG_NONE },
   { "d32", D3D12_RESOURCE_DIMENSION_TEXTURE2D, 256, 256, 1, 1, DXGI_FORMAT_D32_FLOAT,
     D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL },
   { "d24s8", D3D12_RESOURCE_DIMENSION_TEXTURE2D, 256, 256, 1, 1, DXGI_FORMAT_D24_UNORM_S8_UINT,
     D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL },
   { "r32uint", D3D12_RESOURCE_DIMENSION_TEXTURE2D, 256, 256, 1, 1, DXGI_FORMAT_R32_UINT,
     D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS },
};

/* tex_views 的 SRV、UAV 描述符数，顺序与下面的写入次序相同 */
enum {
   D12P_TEX_DESC_SRV_1D,
   D12P_TEX_DESC_SRV_2D,
   D12P_TEX_DESC_SRV_2D_MIP,
   D12P_TEX_DESC_SRV_2D_ARRAY,
   D12P_TEX_DESC_SRV_3D,
   D12P_TEX_DESC_SRV_CUBE,
   D12P_TEX_DESC_SRV_BC1,
   D12P_TEX_DESC_SRV_D32,
   D12P_TEX_DESC_SRV_D24_P0,
   D12P_TEX_DESC_SRV_D24_P1,
   D12P_TEX_DESC_SRV_2D_ZERO,
   D12P_TEX_DESC_SRV_2D_ONE,
   D12P_TEX_DESC_UAV_2D,
   D12P_TEX_DESC_COUNT,
};

/* tex_views 的 RTV 与 DSV 描述符数 */
#define D12P_TEX_RTV_COUNT 5u
#define D12P_TEX_DSV_COUNT 2u

/* 一次建描述符堆。单 GPU，NodeMask 固定为 0 */
static HRESULT
d12p_tex_desc_heap(ID3D12Device *dev, D3D12_DESCRIPTOR_HEAP_TYPE type, UINT count,
                   D3D12_DESCRIPTOR_HEAP_FLAGS flags, ID3D12DescriptorHeap **out)
{
   D3D12_DESCRIPTOR_HEAP_DESC desc;

   memset(&desc, 0, sizeof(desc));
   desc.Type = type;
   desc.NumDescriptors = count;
   desc.Flags = flags;
   desc.NodeMask = 0;
   *out = NULL;
   return dev->lpVtbl->CreateDescriptorHeap(dev, &desc, &IID_ID3D12DescriptorHeap, (void **)out);
}

/* 堆里第 index 个描述符的 CPU 句柄。堆必须已建成。 */
static D3D12_CPU_DESCRIPTOR_HANDLE
d12p_tex_desc_slot(ID3D12DescriptorHeap *heap, UINT index, UINT increment)
{
   D3D12_CPU_DESCRIPTOR_HANDLE h;

   memset(&h, 0, sizeof(h));
   heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(heap, &h);
   h.ptr += (SIZE_T)index * increment;
   return h;
}

/* 同一份 SRV 写进 CPU 侧与着色器可见的 CBV/SRV/UAV 堆 */
static void
d12p_tex_write_srv(ID3D12Device *dev, ID3D12Resource *res, const D3D12_SHADER_RESOURCE_VIEW_DESC *desc,
                   D3D12_CPU_DESCRIPTOR_HANDLE cpu_slot, D3D12_CPU_DESCRIPTOR_HANDLE shader_slot)
{
   dev->lpVtbl->CreateShaderResourceView(dev, res, desc, cpu_slot);
   dev->lpVtbl->CreateShaderResourceView(dev, res, desc, shader_slot);
}

/* 同一份 UAV 写进 CPU 侧与着色器可见的 CBV/SRV/UAV 堆 */
static void
d12p_tex_write_uav(ID3D12Device *dev, ID3D12Resource *res, const D3D12_UNORDERED_ACCESS_VIEW_DESC *desc,
                   D3D12_CPU_DESCRIPTOR_HANDLE cpu_slot, D3D12_CPU_DESCRIPTOR_HANDLE shader_slot)
{
   dev->lpVtbl->CreateUnorderedAccessView(dev, res, NULL, desc, cpu_slot);
   dev->lpVtbl->CreateUnorderedAccessView(dev, res, NULL, desc, shader_slot);
}

/*
 * tex_views：为十种纹理写 13 个 SRV/UAV、5 个 RTV 与 2 个 DSV。SRV/UAV 同时写进
 * CPU 侧堆与着色器可见堆，RTV、DSV 只写进 CPU 侧堆（D3D12 不许着色器可见的 RTV、
 * DSV 堆）。mip 与层的子范围、分量映射（含全强制 0 与全强制 1）与平面切片都覆盖。
 * 写完拷贝一次描述符，设备未移除即通过。
 */
static void
d12p_tex_views(unsigned idx, ID3D12Device *dev)
{
   ID3D12Resource *res[D12P_TEX_RES_COUNT];
   ID3D12DescriptorHeap *cpu_views = NULL, *shader_views = NULL, *rtv_heap = NULL, *dsv_heap = NULL;
   HRESULT res_hr[D12P_TEX_RES_COUNT];
   HRESULT cv_hr = E_FAIL, sv_hr = E_FAIL, rtv_hr = E_FAIL, dsv_hr = E_FAIL, removed = E_FAIL;
   UINT inc_views = 0, inc_rtv = 0, inc_dsv = 0;
   char why[320] = "";
   int ok = 1;

   memset(res, 0, sizeof(res));
   memset(res_hr, 0, sizeof(res_hr));

   for (unsigned i = 0; i < D12P_TEX_RES_COUNT; i++) {
      const D12P_TEX_VIEWRES *c = &d12p_tex_view_resources[i];
      D3D12_RESOURCE_DESC desc;

      d12p_tex_texture_desc(&desc, c->dimension, c->width, c->height, c->depth_or_layers, c->mips, c->format, 1,
                            c->flags);
      res_hr[i] = d12p_tex_committed(dev, &desc, &res[i]);
      printf("D12P-TEX a%u test=tex_views kind=%s format=%s width=%llu height=%u depth=%u mips=%u hr=0x%08lx\n", idx,
             c->kind, d12p_tex_format_name(c->format), (unsigned long long)c->width, c->height,
             c->depth_or_layers, c->mips, (unsigned long)res_hr[i]);
      if (FAILED(res_hr[i]) || res[i] == NULL) {
         ok = 0;
         if (why[0] == '\0')
            snprintf(why, sizeof(why), "kind=%s hr=0x%08lx", c->kind, (unsigned long)res_hr[i]);
      }
   }

   cv_hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, D12P_TEX_DESC_COUNT,
                              D3D12_DESCRIPTOR_HEAP_FLAG_NONE, &cpu_views);
   sv_hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, D12P_TEX_DESC_COUNT,
                              D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, &shader_views);
   rtv_hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV, D12P_TEX_RTV_COUNT,
                               D3D12_DESCRIPTOR_HEAP_FLAG_NONE, &rtv_heap);
   dsv_hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_DSV, D12P_TEX_DSV_COUNT,
                               D3D12_DESCRIPTOR_HEAP_FLAG_NONE, &dsv_heap);
   printf("D12P-TEX a%u test=tex_views heap=cpu_views type=cbv_srv_uav count=%u hr=0x%08lx\n", idx,
          (unsigned)D12P_TEX_DESC_COUNT, (unsigned long)cv_hr);
   printf("D12P-TEX a%u test=tex_views heap=shader_views type=cbv_srv_uav vis=shader count=%u hr=0x%08lx\n", idx,
          (unsigned)D12P_TEX_DESC_COUNT, (unsigned long)sv_hr);
   printf("D12P-TEX a%u test=tex_views heap=rtv type=rtv count=%u hr=0x%08lx\n", idx, (unsigned)D12P_TEX_RTV_COUNT,
          (unsigned long)rtv_hr);
   printf("D12P-TEX a%u test=tex_views heap=dsv type=dsv count=%u hr=0x%08lx\n", idx, (unsigned)D12P_TEX_DSV_COUNT,
          (unsigned long)dsv_hr);

   if (FAILED(cv_hr) || cpu_views == NULL) {
      ok = 0;
      if (why[0] == '\0')
         snprintf(why, sizeof(why), "heap=cpu_views hr=0x%08lx", (unsigned long)cv_hr);
   }
   if (FAILED(sv_hr) || shader_views == NULL) {
      ok = 0;
      if (why[0] == '\0')
         snprintf(why, sizeof(why), "heap=shader_views hr=0x%08lx", (unsigned long)sv_hr);
   }
   if (FAILED(rtv_hr) || rtv_heap == NULL) {
      ok = 0;
      if (why[0] == '\0')
         snprintf(why, sizeof(why), "heap=rtv hr=0x%08lx", (unsigned long)rtv_hr);
   }
   if (FAILED(dsv_hr) || dsv_heap == NULL) {
      ok = 0;
      if (why[0] == '\0')
         snprintf(why, sizeof(why), "heap=dsv hr=0x%08lx", (unsigned long)dsv_hr);
   }

   inc_views = ok ? dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV) : 0;
   inc_rtv = ok ? dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV) : 0;
   inc_dsv = ok ? dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_DSV) : 0;
   if (ok && (inc_views == 0 || inc_rtv == 0 || inc_dsv == 0)) {
      ok = 0;
      snprintf(why, sizeof(why), "increment=views:%u rtv:%u dsv:%u", inc_views, inc_rtv, inc_dsv);
   }

   if (ok) {
      D3D12_SHADER_RESOURCE_VIEW_DESC srv;
      D3D12_UNORDERED_ACCESS_VIEW_DESC uav;
      D3D12_RENDER_TARGET_VIEW_DESC rtv;
      D3D12_DEPTH_STENCIL_VIEW_DESC dsv;
      D3D12_CPU_DESCRIPTOR_HANDLE cpu_slot, shader_slot;

      /* SRV 0：一维，整张 */
      memset(&srv, 0, sizeof(srv));
      srv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
      srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE1D;
      srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
      srv.Texture1D.MostDetailedMip = 0;
      srv.Texture1D.MipLevels = 1;
      cpu_slot = d12p_tex_desc_slot(cpu_views, D12P_TEX_DESC_SRV_1D, inc_views);
      shader_slot = d12p_tex_desc_slot(shader_views, D12P_TEX_DESC_SRV_1D, inc_views);
      d12p_tex_write_srv(dev, res[D12P_TEX_RES_1D], &srv, cpu_slot, shader_slot);
      printf("D12P-TEX a%u test=tex_views view=srv_1d dimension=texture1d slot=%u mip=0 levels=1\n", idx,
             (unsigned)D12P_TEX_DESC_SRV_1D);

      /* SRV 1：二维，带分量映射（R=1、G=2、B=3、A=0） */
      memset(&srv, 0, sizeof(srv));
      srv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
      srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
      srv.Shader4ComponentMapping =
          D3D12_ENCODE_SHADER_4_COMPONENT_MAPPING(D3D12_SHADER_COMPONENT_MAPPING_FROM_MEMORY_COMPONENT_1,
                                                 D3D12_SHADER_COMPONENT_MAPPING_FROM_MEMORY_COMPONENT_2,
                                                 D3D12_SHADER_COMPONENT_MAPPING_FROM_MEMORY_COMPONENT_3,
                                                 D3D12_SHADER_COMPONENT_MAPPING_FROM_MEMORY_COMPONENT_0);
      srv.Texture2D.MostDetailedMip = 0;
      srv.Texture2D.MipLevels = 1;
      srv.Texture2D.PlaneSlice = 0;
      cpu_slot = d12p_tex_desc_slot(cpu_views, D12P_TEX_DESC_SRV_2D, inc_views);
      shader_slot = d12p_tex_desc_slot(shader_views, D12P_TEX_DESC_SRV_2D, inc_views);
      d12p_tex_write_srv(dev, res[D12P_TEX_RES_2D], &srv, cpu_slot, shader_slot);
      printf("D12P-TEX a%u test=tex_views view=srv_2d dimension=texture2d slot=%u mip=0 levels=1 mapping=1230\n", idx,
             (unsigned)D12P_TEX_DESC_SRV_2D);

      /* SRV 2：9 级 mip 链的二维，取 mip 2 起的 3 级 */
      memset(&srv, 0, sizeof(srv));
      srv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
      srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
      srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
      srv.Texture2D.MostDetailedMip = 2;
      srv.Texture2D.MipLevels = 3;
      srv.Texture2D.PlaneSlice = 0;
      cpu_slot = d12p_tex_desc_slot(cpu_views, D12P_TEX_DESC_SRV_2D_MIP, inc_views);
      shader_slot = d12p_tex_desc_slot(shader_views, D12P_TEX_DESC_SRV_2D_MIP, inc_views);
      d12p_tex_write_srv(dev, res[D12P_TEX_RES_MIPS], &srv, cpu_slot, shader_slot);
      printf("D12P-TEX a%u test=tex_views view=srv_2d_mip dimension=texture2d slot=%u mip=2 levels=3\n", idx,
             (unsigned)D12P_TEX_DESC_SRV_2D_MIP);

      /* SRV 3：二维数组，取层 1 起的 2 层 */
      memset(&srv, 0, sizeof(srv));
      srv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
      srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
      srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
      srv.Texture2DArray.MostDetailedMip = 0;
      srv.Texture2DArray.MipLevels = 1;
      srv.Texture2DArray.FirstArraySlice = 1;
      srv.Texture2DArray.ArraySize = 2;
      srv.Texture2DArray.PlaneSlice = 0;
      cpu_slot = d12p_tex_desc_slot(cpu_views, D12P_TEX_DESC_SRV_2D_ARRAY, inc_views);
      shader_slot = d12p_tex_desc_slot(shader_views, D12P_TEX_DESC_SRV_2D_ARRAY, inc_views);
      d12p_tex_write_srv(dev, res[D12P_TEX_RES_2D_ARRAY], &srv, cpu_slot, shader_slot);
      printf("D12P-TEX a%u test=tex_views view=srv_2d_array dimension=texture2darray slot=%u mip=0 levels=1 "
             "first_layer=1 layers=2\n",
             idx, (unsigned)D12P_TEX_DESC_SRV_2D_ARRAY);

      /* SRV 4：三维 */
      memset(&srv, 0, sizeof(srv));
      srv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
      srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
      srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
      srv.Texture3D.MostDetailedMip = 0;
      srv.Texture3D.MipLevels = 1;
      cpu_slot = d12p_tex_desc_slot(cpu_views, D12P_TEX_DESC_SRV_3D, inc_views);
      shader_slot = d12p_tex_desc_slot(shader_views, D12P_TEX_DESC_SRV_3D, inc_views);
      d12p_tex_write_srv(dev, res[D12P_TEX_RES_3D], &srv, cpu_slot, shader_slot);
      printf("D12P-TEX a%u test=tex_views view=srv_3d dimension=texture3d slot=%u mip=0 levels=1\n", idx,
             (unsigned)D12P_TEX_DESC_SRV_3D);

      /* SRV 5：立方（二维纹理加 6 层） */
      memset(&srv, 0, sizeof(srv));
      srv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
      srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
      srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
      srv.TextureCube.MostDetailedMip = 0;
      srv.TextureCube.MipLevels = 1;
      cpu_slot = d12p_tex_desc_slot(cpu_views, D12P_TEX_DESC_SRV_CUBE, inc_views);
      shader_slot = d12p_tex_desc_slot(shader_views, D12P_TEX_DESC_SRV_CUBE, inc_views);
      d12p_tex_write_srv(dev, res[D12P_TEX_RES_CUBE], &srv, cpu_slot, shader_slot);
      printf("D12P-TEX a%u test=tex_views view=srv_cube dimension=texturecube slot=%u mip=0 levels=1\n", idx,
             (unsigned)D12P_TEX_DESC_SRV_CUBE);

      /* SRV 6：BC1 */
      memset(&srv, 0, sizeof(srv));
      srv.Format = DXGI_FORMAT_BC1_UNORM;
      srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
      srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
      srv.Texture2D.MostDetailedMip = 0;
      srv.Texture2D.MipLevels = 1;
      srv.Texture2D.PlaneSlice = 0;
      cpu_slot = d12p_tex_desc_slot(cpu_views, D12P_TEX_DESC_SRV_BC1, inc_views);
      shader_slot = d12p_tex_desc_slot(shader_views, D12P_TEX_DESC_SRV_BC1, inc_views);
      d12p_tex_write_srv(dev, res[D12P_TEX_RES_BC1], &srv, cpu_slot, shader_slot);
      printf("D12P-TEX a%u test=tex_views view=srv_bc1 dimension=texture2d slot=%u format=BC1_UNORM\n", idx,
             (unsigned)D12P_TEX_DESC_SRV_BC1);

      /* SRV 7：D32_FLOAT，按 R32_FLOAT 取样 */
      memset(&srv, 0, sizeof(srv));
      srv.Format = DXGI_FORMAT_R32_FLOAT;
      srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
      srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
      srv.Texture2D.MostDetailedMip = 0;
      srv.Texture2D.MipLevels = 1;
      srv.Texture2D.PlaneSlice = 0;
      cpu_slot = d12p_tex_desc_slot(cpu_views, D12P_TEX_DESC_SRV_D32, inc_views);
      shader_slot = d12p_tex_desc_slot(shader_views, D12P_TEX_DESC_SRV_D32, inc_views);
      d12p_tex_write_srv(dev, res[D12P_TEX_RES_D32], &srv, cpu_slot, shader_slot);
      printf("D12P-TEX a%u test=tex_views view=srv_d32 dimension=texture2d slot=%u format=R32_FLOAT\n", idx,
             (unsigned)D12P_TEX_DESC_SRV_D32);

      /* SRV 8：D24_UNORM_S8_UINT 的深度平面（0），模板平面（1） */
      memset(&srv, 0, sizeof(srv));
      srv.Format = DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
      srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
      srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
      srv.Texture2D.MostDetailedMip = 0;
      srv.Texture2D.MipLevels = 1;
      srv.Texture2D.PlaneSlice = 0;
      cpu_slot = d12p_tex_desc_slot(cpu_views, D12P_TEX_DESC_SRV_D24_P0, inc_views);
      shader_slot = d12p_tex_desc_slot(shader_views, D12P_TEX_DESC_SRV_D24_P0, inc_views);
      d12p_tex_write_srv(dev, res[D12P_TEX_RES_D24S8], &srv, cpu_slot, shader_slot);
      printf("D12P-TEX a%u test=tex_views view=srv_d24_plane0 dimension=texture2d slot=%u plane=0 "
             "format=R24_UNORM_X8_TYPELESS\n",
             idx, (unsigned)D12P_TEX_DESC_SRV_D24_P0);

      memset(&srv, 0, sizeof(srv));
      srv.Format = DXGI_FORMAT_X24_TYPELESS_G8_UINT;
      srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
      srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
      srv.Texture2D.MostDetailedMip = 0;
      srv.Texture2D.MipLevels = 1;
      srv.Texture2D.PlaneSlice = 1;
      cpu_slot = d12p_tex_desc_slot(cpu_views, D12P_TEX_DESC_SRV_D24_P1, inc_views);
      shader_slot = d12p_tex_desc_slot(shader_views, D12P_TEX_DESC_SRV_D24_P1, inc_views);
      d12p_tex_write_srv(dev, res[D12P_TEX_RES_D24S8], &srv, cpu_slot, shader_slot);
      printf("D12P-TEX a%u test=tex_views view=srv_d24_plane1 dimension=texture2d slot=%u plane=1 "
             "format=X24_TYPELESS_G8_UINT\n",
             idx, (unsigned)D12P_TEX_DESC_SRV_D24_P1);

      /* SRV 9：二维，分量映射全强制 0（编码 0x1924） */
      memset(&srv, 0, sizeof(srv));
      srv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
      srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
      srv.Shader4ComponentMapping =
          D3D12_ENCODE_SHADER_4_COMPONENT_MAPPING(D3D12_SHADER_COMPONENT_MAPPING_FORCE_VALUE_0,
                                                 D3D12_SHADER_COMPONENT_MAPPING_FORCE_VALUE_0,
                                                 D3D12_SHADER_COMPONENT_MAPPING_FORCE_VALUE_0,
                                                 D3D12_SHADER_COMPONENT_MAPPING_FORCE_VALUE_0);
      srv.Texture2D.MostDetailedMip = 0;
      srv.Texture2D.MipLevels = 1;
      srv.Texture2D.PlaneSlice = 0;
      cpu_slot = d12p_tex_desc_slot(cpu_views, D12P_TEX_DESC_SRV_2D_ZERO, inc_views);
      shader_slot = d12p_tex_desc_slot(shader_views, D12P_TEX_DESC_SRV_2D_ZERO, inc_views);
      d12p_tex_write_srv(dev, res[D12P_TEX_RES_2D], &srv, cpu_slot, shader_slot);
      printf("D12P-TEX a%u test=tex_views view=srv_2d_zero dimension=texture2d slot=%u mip=0 levels=1 "
             "mapping=1924\n",
             idx, (unsigned)D12P_TEX_DESC_SRV_2D_ZERO);

      /* SRV 10：二维，分量映射全强制 1（编码 0x1B6D） */
      memset(&srv, 0, sizeof(srv));
      srv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
      srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
      srv.Shader4ComponentMapping =
          D3D12_ENCODE_SHADER_4_COMPONENT_MAPPING(D3D12_SHADER_COMPONENT_MAPPING_FORCE_VALUE_1,
                                                 D3D12_SHADER_COMPONENT_MAPPING_FORCE_VALUE_1,
                                                 D3D12_SHADER_COMPONENT_MAPPING_FORCE_VALUE_1,
                                                 D3D12_SHADER_COMPONENT_MAPPING_FORCE_VALUE_1);
      srv.Texture2D.MostDetailedMip = 0;
      srv.Texture2D.MipLevels = 1;
      srv.Texture2D.PlaneSlice = 0;
      cpu_slot = d12p_tex_desc_slot(cpu_views, D12P_TEX_DESC_SRV_2D_ONE, inc_views);
      shader_slot = d12p_tex_desc_slot(shader_views, D12P_TEX_DESC_SRV_2D_ONE, inc_views);
      d12p_tex_write_srv(dev, res[D12P_TEX_RES_2D], &srv, cpu_slot, shader_slot);
      printf("D12P-TEX a%u test=tex_views view=srv_2d_one dimension=texture2d slot=%u mip=0 levels=1 "
             "mapping=1B6D\n",
             idx, (unsigned)D12P_TEX_DESC_SRV_2D_ONE);

      /* UAV：二维 R32_UINT，带无序访问标志的资源 */
      memset(&uav, 0, sizeof(uav));
      uav.Format = DXGI_FORMAT_R32_UINT;
      uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
      uav.Texture2D.MipSlice = 0;
      uav.Texture2D.PlaneSlice = 0;
      cpu_slot = d12p_tex_desc_slot(cpu_views, D12P_TEX_DESC_UAV_2D, inc_views);
      shader_slot = d12p_tex_desc_slot(shader_views, D12P_TEX_DESC_UAV_2D, inc_views);
      d12p_tex_write_uav(dev, res[D12P_TEX_RES_UAV2D], &uav, cpu_slot, shader_slot);
      printf("D12P-TEX a%u test=tex_views view=uav_2d dimension=texture2d slot=%u mip=0 format=R32_UINT\n", idx,
             (unsigned)D12P_TEX_DESC_UAV_2D);

      /* RTV 0：一维 */
      memset(&rtv, 0, sizeof(rtv));
      rtv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
      rtv.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE1D;
      rtv.Texture1D.MipSlice = 0;
      dev->lpVtbl->CreateRenderTargetView(dev, res[D12P_TEX_RES_1D], &rtv,
                                          d12p_tex_desc_slot(rtv_heap, 0, inc_rtv));
      printf("D12P-TEX a%u test=tex_views view=rtv_1d dimension=texture1d slot=0 mip=0\n", idx);

      /* RTV 1：9 级 mip 链的 mip 2 */
      memset(&rtv, 0, sizeof(rtv));
      rtv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
      rtv.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
      rtv.Texture2D.MipSlice = 2;
      rtv.Texture2D.PlaneSlice = 0;
      dev->lpVtbl->CreateRenderTargetView(dev, res[D12P_TEX_RES_MIPS], &rtv, d12p_tex_desc_slot(rtv_heap, 1, inc_rtv));
      printf("D12P-TEX a%u test=tex_views view=rtv_2d_mip dimension=texture2d slot=1 mip=2\n", idx);

      /* RTV 2：二维数组，取层 1 起的 2 层 */
      memset(&rtv, 0, sizeof(rtv));
      rtv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
      rtv.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2DARRAY;
      rtv.Texture2DArray.MipSlice = 0;
      rtv.Texture2DArray.FirstArraySlice = 1;
      rtv.Texture2DArray.ArraySize = 2;
      rtv.Texture2DArray.PlaneSlice = 0;
      dev->lpVtbl->CreateRenderTargetView(dev, res[D12P_TEX_RES_2D_ARRAY], &rtv,
                                          d12p_tex_desc_slot(rtv_heap, 2, inc_rtv));
      printf("D12P-TEX a%u test=tex_views view=rtv_2d_array dimension=texture2darray slot=2 mip=0 "
             "first_layer=1 layers=2\n",
             idx);

      /* RTV 3：三维 */
      memset(&rtv, 0, sizeof(rtv));
      rtv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
      rtv.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE3D;
      rtv.Texture3D.MipSlice = 0;
      rtv.Texture3D.FirstWSlice = 0;
      rtv.Texture3D.WSize = 32;
      dev->lpVtbl->CreateRenderTargetView(dev, res[D12P_TEX_RES_3D], &rtv, d12p_tex_desc_slot(rtv_heap, 3, inc_rtv));
      printf("D12P-TEX a%u test=tex_views view=rtv_3d dimension=texture3d slot=3 mip=0 first_w=0 depth=32\n", idx);

      /* RTV 4：立方的 6 层 */
      memset(&rtv, 0, sizeof(rtv));
      rtv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
      rtv.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2DARRAY;
      rtv.Texture2DArray.MipSlice = 0;
      rtv.Texture2DArray.FirstArraySlice = 0;
      rtv.Texture2DArray.ArraySize = 6;
      rtv.Texture2DArray.PlaneSlice = 0;
      dev->lpVtbl->CreateRenderTargetView(dev, res[D12P_TEX_RES_CUBE], &rtv, d12p_tex_desc_slot(rtv_heap, 4, inc_rtv));
      printf("D12P-TEX a%u test=tex_views view=rtv_cube dimension=texture2darray slot=4 mip=0 layers=6\n", idx);

      /* DSV 0：D32_FLOAT */
      memset(&dsv, 0, sizeof(dsv));
      dsv.Format = DXGI_FORMAT_D32_FLOAT;
      dsv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
      dsv.Flags = D3D12_DSV_FLAG_NONE;
      dsv.Texture2D.MipSlice = 0;
      dev->lpVtbl->CreateDepthStencilView(dev, res[D12P_TEX_RES_D32], &dsv,
                                          d12p_tex_desc_slot(dsv_heap, 0, inc_dsv));
      printf("D12P-TEX a%u test=tex_views view=dsv_d32 dimension=texture2d slot=0 mip=0 flags=0x0\n", idx);

      /* DSV 1：D24_UNORM_S8_UINT */
      memset(&dsv, 0, sizeof(dsv));
      dsv.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
      dsv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
      dsv.Flags = D3D12_DSV_FLAG_NONE;
      dsv.Texture2D.MipSlice = 0;
      dev->lpVtbl->CreateDepthStencilView(dev, res[D12P_TEX_RES_D24S8], &dsv,
                                          d12p_tex_desc_slot(dsv_heap, 1, inc_dsv));
      printf("D12P-TEX a%u test=tex_views view=dsv_d24 dimension=texture2d slot=1 mip=0 flags=0x0\n", idx);

      dev->lpVtbl->CopyDescriptorsSimple(dev, D12P_TEX_DESC_COUNT,
                                         d12p_tex_desc_slot(shader_views, 0, inc_views),
                                         d12p_tex_desc_slot(cpu_views, 0, inc_views),
                                         D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
      printf("D12P-TEX a%u test=tex_views op=copy_simple descriptors=%u from=cpu_views to=shader_views type="
             "cbv_srv_uav\n",
             idx, (unsigned)D12P_TEX_DESC_COUNT);
   }

   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   printf("D12P-TEX a%u test=tex_views views=%u rtv=%u dsv=%u removed=0x%08lx\n", idx,
          (unsigned)D12P_TEX_DESC_COUNT, (unsigned)D12P_TEX_RTV_COUNT, (unsigned)D12P_TEX_DSV_COUNT,
          (unsigned long)removed);
   if (ok && removed != S_OK) {
      ok = 0;
      snprintf(why, sizeof(why), "removed=0x%08lx", (unsigned long)removed);
   }

   for (unsigned i = 0; i < D12P_TEX_RES_COUNT; i++)
      if (res[i] != NULL)
         res[i]->lpVtbl->Release(res[i]);
   if (dsv_heap != NULL)
      dsv_heap->lpVtbl->Release(dsv_heap);
   if (rtv_heap != NULL)
      rtv_heap->lpVtbl->Release(rtv_heap);
   if (shader_views != NULL)
      shader_views->lpVtbl->Release(shader_views);
   if (cpu_views != NULL)
      cpu_views->lpVtbl->Release(cpu_views);

   d12p_test("tex_views", ok, ok ? "" : why);
}

/* tex_sampler 的 12 种过滤：八种点与线性的组合、两种各向异性、两种比较 */
static const D3D12_FILTER d12p_tex_filters[12] = {
   D3D12_FILTER_MIN_MAG_MIP_POINT,
   D3D12_FILTER_MIN_MAG_POINT_MIP_LINEAR,
   D3D12_FILTER_MIN_POINT_MAG_LINEAR_MIP_POINT,
   D3D12_FILTER_MIN_POINT_MAG_MIP_LINEAR,
   D3D12_FILTER_MIN_LINEAR_MAG_MIP_POINT,
   D3D12_FILTER_MIN_LINEAR_MAG_POINT_MIP_LINEAR,
   D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT,
   D3D12_FILTER_MIN_MAG_MIP_LINEAR,
   D3D12_FILTER_MIN_MAG_ANISOTROPIC_MIP_POINT,
   D3D12_FILTER_ANISOTROPIC,
   D3D12_FILTER_COMPARISON_MIN_MAG_MIP_LINEAR,
   D3D12_FILTER_COMPARISON_ANISOTROPIC,
};

static const char *
d12p_tex_filter_name(D3D12_FILTER filter)
{
   switch (filter) {
   case D3D12_FILTER_MIN_MAG_MIP_POINT: return "min_mag_mip_point";
   case D3D12_FILTER_MIN_MAG_POINT_MIP_LINEAR: return "min_mag_point_mip_linear";
   case D3D12_FILTER_MIN_POINT_MAG_LINEAR_MIP_POINT: return "min_point_mag_linear_mip_point";
   case D3D12_FILTER_MIN_POINT_MAG_MIP_LINEAR: return "min_point_mag_mip_linear";
   case D3D12_FILTER_MIN_LINEAR_MAG_MIP_POINT: return "min_linear_mag_mip_point";
   case D3D12_FILTER_MIN_LINEAR_MAG_POINT_MIP_LINEAR: return "min_linear_mag_point_mip_linear";
   case D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT: return "min_mag_linear_mip_point";
   case D3D12_FILTER_MIN_MAG_MIP_LINEAR: return "min_mag_mip_linear";
   case D3D12_FILTER_MIN_MAG_ANISOTROPIC_MIP_POINT: return "min_mag_anisotropic_mip_point";
   case D3D12_FILTER_ANISOTROPIC: return "anisotropic";
   case D3D12_FILTER_COMPARISON_MIN_MAG_MIP_LINEAR: return "comparison_min_mag_mip_linear";
   case D3D12_FILTER_COMPARISON_ANISOTROPIC: return "comparison_anisotropic";
   default: return "other";
   }
}

static const char *
d12p_tex_address_name(D3D12_TEXTURE_ADDRESS_MODE mode)
{
   switch (mode) {
   case D3D12_TEXTURE_ADDRESS_MODE_WRAP: return "wrap";
   case D3D12_TEXTURE_ADDRESS_MODE_MIRROR: return "mirror";
   case D3D12_TEXTURE_ADDRESS_MODE_CLAMP: return "clamp";
   case D3D12_TEXTURE_ADDRESS_MODE_BORDER: return "border";
   case D3D12_TEXTURE_ADDRESS_MODE_MIRROR_ONCE: return "mirror_once";
   default: return "other";
   }
}

/* 过滤器带比较归约时填比较函数，其余填 NONE */
static int
d12p_tex_filter_is_comparison(D3D12_FILTER filter)
{
   return filter == D3D12_FILTER_COMPARISON_MIN_MAG_MIP_LINEAR || filter == D3D12_FILTER_COMPARISON_ANISOTROPIC;
}

/* 过滤器的各向异性组合，填最大各向异性 4 以便与单独的 16 区分 */
static int
d12p_tex_filter_is_anisotropic(D3D12_FILTER filter)
{
   return filter == D3D12_FILTER_MIN_MAG_ANISOTROPIC_MIP_POINT || filter == D3D12_FILTER_ANISOTROPIC ||
          filter == D3D12_FILTER_COMPARISON_ANISOTROPIC;
}

/*
 * tex_sampler：在着色器可见的采样器堆上写 12 种过滤、五种寻址、一个比较采样器、
 * 一个各向异性 16 与一个浮点边框色的采样器，再写一个整数边框色的采样器（最高
 * 着色器模型低于 6.7 或取不到 ID3D12Device11 时打 SKIP，不计入判定）。另建一个
 * 带两个静态采样器的 1.0 版根签名。设备未移除即通过。
 */
static void
d12p_tex_sampler(unsigned idx, ID3D12Device *dev)
{
   static const D3D12_TEXTURE_ADDRESS_MODE addresses[5] = {
      D3D12_TEXTURE_ADDRESS_MODE_WRAP,
      D3D12_TEXTURE_ADDRESS_MODE_MIRROR,
      D3D12_TEXTURE_ADDRESS_MODE_CLAMP,
      D3D12_TEXTURE_ADDRESS_MODE_BORDER,
      D3D12_TEXTURE_ADDRESS_MODE_MIRROR_ONCE,
   };
   const UINT count = 24;
   ID3D12DescriptorHeap *heap = NULL;
   ID3D12Device11 *dev11 = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3DBlob *blob = NULL, *err = NULL;
   D3D12_FEATURE_DATA_SHADER_MODEL sm;
   D3D12_SAMPLER_DESC sd;
   HRESULT hhr = E_FAIL, smhr = E_FAIL, qhr = E_FAIL, serhr = E_FAIL, crhr = E_FAIL, removed = E_FAIL;
   UINT inc = 0;
   unsigned written = 0;
   int ok = 1;
   char why[320] = "";

   memset(&sm, 0, sizeof(sm));
   sm.HighestShaderModel = D3D_SHADER_MODEL_6_7;
   smhr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_SHADER_MODEL, &sm, (UINT)sizeof(sm));
   printf("D12P-TEX a%u test=tex_sampler shader_model_hr=0x%08lx model=0x%x\n", idx, (unsigned long)smhr,
          SUCCEEDED(smhr) ? (unsigned)sm.HighestShaderModel : 0u);

   hhr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, count,
                            D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, &heap);
   printf("D12P-TEX a%u test=tex_sampler heap=sampler type=sampler vis=shader count=%u hr=0x%08lx\n", idx, count,
          (unsigned long)hhr);
   if (FAILED(hhr) || heap == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "heap=sampler count=%u hr=0x%08lx", count, (unsigned long)hhr);
   }
   inc = ok ? dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER) : 0;
   if (ok && inc == 0) {
      ok = 0;
      snprintf(why, sizeof(why), "type=sampler increment=0");
   }

   if (ok) {
      memset(&sd, 0, sizeof(sd));
      sd.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
      sd.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
      sd.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
      sd.MipLODBias = 0.0f;
      sd.MaxAnisotropy = 1;
      sd.ComparisonFunc = D3D12_COMPARISON_FUNC_NONE;
      sd.MinLOD = 0.0f;
      sd.MaxLOD = D3D12_FLOAT32_MAX;

      /* 12 种过滤 */
      for (unsigned i = 0; i < 12u; i++) {
         sd.Filter = d12p_tex_filters[i];
         sd.ComparisonFunc = d12p_tex_filter_is_comparison(sd.Filter) ? D3D12_COMPARISON_FUNC_LESS
                                                                      : D3D12_COMPARISON_FUNC_NONE;
         sd.MaxAnisotropy = d12p_tex_filter_is_anisotropic(sd.Filter) ? 4u : 1u;
         dev->lpVtbl->CreateSampler(dev, &sd, d12p_tex_desc_slot(heap, i, inc));
         printf("D12P-TEX a%u test=tex_sampler kind=filter slot=%u filter=%s value=0x%x address=clamp aniso=%u "
                "compare=%u\n",
                idx, i, d12p_tex_filter_name(sd.Filter), (unsigned)sd.Filter, sd.MaxAnisotropy,
                (unsigned)sd.ComparisonFunc);
         written++;
      }

      /* 五种寻址：过滤固定为三线性 */
      sd.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
      sd.ComparisonFunc = D3D12_COMPARISON_FUNC_NONE;
      sd.MaxAnisotropy = 1;
      for (unsigned i = 0; i < 5u; i++) {
         sd.AddressU = addresses[i];
         sd.AddressV = addresses[i];
         sd.AddressW = addresses[i];
         dev->lpVtbl->CreateSampler(dev, &sd, d12p_tex_desc_slot(heap, 12u + i, inc));
         printf("D12P-TEX a%u test=tex_sampler kind=address slot=%u address_u=%s address_v=%s address_w=%s "
                "value=0x%x\n",
                idx, 12u + i, d12p_tex_address_name(sd.AddressU), d12p_tex_address_name(sd.AddressV),
                d12p_tex_address_name(sd.AddressW), (unsigned)addresses[i]);
         written++;
      }

      /* 比较采样器 */
      memset(&sd, 0, sizeof(sd));
      sd.Filter = D3D12_FILTER_COMPARISON_MIN_MAG_MIP_LINEAR;
      sd.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
      sd.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
      sd.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
      sd.MaxAnisotropy = 1;
      sd.ComparisonFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
      sd.MaxLOD = D3D12_FLOAT32_MAX;
      dev->lpVtbl->CreateSampler(dev, &sd, d12p_tex_desc_slot(heap, 17u, inc));
      printf("D12P-TEX a%u test=tex_sampler kind=comparison slot=17 filter=%s compare=%u\n", idx,
             d12p_tex_filter_name(sd.Filter), (unsigned)sd.ComparisonFunc);
      written++;

      /* 各向异性 16 */
      sd.Filter = D3D12_FILTER_ANISOTROPIC;
      sd.ComparisonFunc = D3D12_COMPARISON_FUNC_NONE;
      sd.MaxAnisotropy = 16;
      sd.AddressU = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
      sd.AddressV = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
      sd.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
      dev->lpVtbl->CreateSampler(dev, &sd, d12p_tex_desc_slot(heap, 18u, inc));
      printf("D12P-TEX a%u test=tex_sampler kind=aniso slot=18 filter=%s aniso=%u\n", idx,
             d12p_tex_filter_name(sd.Filter), sd.MaxAnisotropy);
      written++;

      /* 浮点边框色 */
      sd.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
      sd.AddressU = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
      sd.AddressV = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
      sd.AddressW = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
      sd.MaxAnisotropy = 1;
      sd.ComparisonFunc = D3D12_COMPARISON_FUNC_NONE;
      sd.BorderColor[0] = 1.0f;
      sd.BorderColor[1] = 0.5f;
      sd.BorderColor[2] = 0.25f;
      sd.BorderColor[3] = 0.0f;
      dev->lpVtbl->CreateSampler(dev, &sd, d12p_tex_desc_slot(heap, 19u, inc));
      printf("D12P-TEX a%u test=tex_sampler kind=border_float slot=19 address=border border=1.0,0.5,0.25,0.0\n",
             idx);
      written++;

      /* 整数边框色：SDK 与 DDI 头没有单独的整数边框色能力位，微软要求着色器模型
       * 6.7 且取到 ID3D12Device11；两者缺一时打 SKIP */
      qhr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D12Device11, (void **)&dev11);
      if (FAILED(smhr) || sm.HighestShaderModel < D3D_SHADER_MODEL_6_7 || FAILED(qhr) || dev11 == NULL) {
         printf("D12P-TEX a%u test=tex_sampler kind=border_uint SKIP shader_model_hr=0x%08lx model=0x%x "
                "device11_hr=0x%08lx\n",
                idx, (unsigned long)smhr, SUCCEEDED(smhr) ? (unsigned)sm.HighestShaderModel : 0u,
                (unsigned long)qhr);
      } else {
         D3D12_SAMPLER_DESC2 sd2;
         D3D12_SAMPLER_DESC2 *p2 = &sd2;

         memset(&sd2, 0, sizeof(sd2));
         sd2.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
         sd2.AddressU = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
         sd2.AddressV = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
         sd2.AddressW = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
         sd2.MipLODBias = 0.0f;
         sd2.MaxAnisotropy = 1;
         sd2.ComparisonFunc = D3D12_COMPARISON_FUNC_NONE;
         sd2.UintBorderColor[0] = 0u;
         sd2.UintBorderColor[1] = 0u;
         sd2.UintBorderColor[2] = 0u;
         sd2.UintBorderColor[3] = 1u;
         sd2.MinLOD = 0.0f;
         sd2.MaxLOD = D3D12_FLOAT32_MAX;
         sd2.Flags = D3D12_SAMPLER_FLAG_UINT_BORDER_COLOR;
         dev11->lpVtbl->CreateSampler2(dev11, p2, d12p_tex_desc_slot(heap, 20u, inc));
         printf("D12P-TEX a%u test=tex_sampler kind=border_uint slot=20 address=border border=0,0,0,1 "
                "flags=0x%x\n",
                idx, (unsigned)sd2.Flags);
         written++;
      }
   }

   /* 带两个静态采样器的根签名：一个各向异性 16 的 WRAP，一个比较的 BORDER */
   if (ok) {
      D3D12_STATIC_SAMPLER_DESC statics[2];
      D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;

      memset(statics, 0, sizeof(statics));
      statics[0].Filter = D3D12_FILTER_ANISOTROPIC;
      statics[0].AddressU = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
      statics[0].AddressV = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
      statics[0].AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
      statics[0].MaxAnisotropy = 16;
      statics[0].ComparisonFunc = D3D12_COMPARISON_FUNC_NONE;
      statics[0].BorderColor = D3D12_STATIC_BORDER_COLOR_TRANSPARENT_BLACK;
      statics[0].MinLOD = 0.0f;
      statics[0].MaxLOD = D3D12_FLOAT32_MAX;
      statics[0].ShaderRegister = 0;
      statics[0].RegisterSpace = 0;
      statics[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

      statics[1].Filter = D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
      statics[1].AddressU = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
      statics[1].AddressV = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
      statics[1].AddressW = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
      statics[1].MaxAnisotropy = 1;
      statics[1].ComparisonFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
      statics[1].BorderColor = D3D12_STATIC_BORDER_COLOR_OPAQUE_WHITE;
      statics[1].MinLOD = 0.0f;
      statics[1].MaxLOD = D3D12_FLOAT32_MAX;
      statics[1].ShaderRegister = 1;
      statics[1].RegisterSpace = 0;
      statics[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

      memset(&ver, 0, sizeof(ver));
      ver.Version = D3D_ROOT_SIGNATURE_VERSION_1_0;
      ver.Desc_1_0.NumParameters = 0;
      ver.Desc_1_0.pParameters = NULL;
      ver.Desc_1_0.NumStaticSamplers = 2;
      ver.Desc_1_0.pStaticSamplers = statics;
      ver.Desc_1_0.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;

      serhr = D3D12SerializeVersionedRootSignature(&ver, &blob, &err);
      if (err != NULL) {
         err->lpVtbl->Release(err);
         err = NULL;
      }
      if (SUCCEEDED(serhr) && blob != NULL) {
         crhr = dev->lpVtbl->CreateRootSignature(dev, 0, blob->lpVtbl->GetBufferPointer(blob),
                                                 blob->lpVtbl->GetBufferSize(blob), &IID_ID3D12RootSignature,
                                                 (void **)&rs);
      }
      printf("D12P-TEX a%u test=tex_sampler root_signature serialize_hr=0x%08lx create_hr=0x%08lx "
             "static_samplers=2\n",
             idx, (unsigned long)serhr, (unsigned long)crhr);
      if (FAILED(serhr) || blob == NULL) {
         ok = 0;
         snprintf(why, sizeof(why), "root_signature serialize_hr=0x%08lx", (unsigned long)serhr);
      } else if (FAILED(crhr) || rs == NULL) {
         ok = 0;
         snprintf(why, sizeof(why), "root_signature create_hr=0x%08lx", (unsigned long)crhr);
      }
   }

   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   printf("D12P-TEX a%u test=tex_sampler samplers=%u root_signature=%s removed=0x%08lx\n", idx, written,
          rs != NULL ? "created" : "none", (unsigned long)removed);
   if (ok && removed != S_OK) {
      ok = 0;
      snprintf(why, sizeof(why), "removed=0x%08lx", (unsigned long)removed);
   }

   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (blob != NULL)
      blob->lpVtbl->Release(blob);
   if (dev11 != NULL)
      dev11->lpVtbl->Release(dev11);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);

   d12p_test("tex_sampler", ok, ok ? "" : why);
}

/* ---- tex_minlod：SRV 的 ResourceMinLODClamp 与采样器 MinLOD ----------------
 *
 * 着色器取 -gsh 组的 cs_tex_minlod（d3d12probe_gsh_dxil.h）：两张 SRV t0、t1，
 * 表内采样器 s0，在纹理中心 SampleLevel(0)，Pack 成 R、G、B、A 字节写进原始
 * UAV 的两个双字。纹理是 4x4、三级 mip 的 R8G8B8A8_UNORM，每级一种颜色，建在
 * UMA 自定义堆上，用 WriteToSubresource 写入。
 *
 * 四轮派发，每轮各写 UAV 缓冲的两个双字（视图的 FirstElement 错开）。原始视图的
 * 起点要按 16 字节对齐（d3d12.h 的 D3D12_RAW_UAV_SRV_BYTE_ALIGNMENT），每轮因此
 * 占 4 个双字，只用前两个；起点不对齐时 WARP 以 DXGI_ERROR_INVALID_CALL 移除设备。
 * 资源值 0、1、1.5 与采样器值 0、2 的六种组合都在其中。采样器的过滤是
 * MIN_MAG_POINT_MIP_LINEAR，有效 LOD 是 max(资源值, 采样器值)：0 得第 0 级，1 得
 * 第 1 级，1.5 得第 1、2 级各半的混合色，2 得第 2 级。混合色逐字节容差 2，其余
 * 逐字节相等。不开窗口，不绘制。 */

#define D12P_TEX_MINLOD_W 4u
#define D12P_TEX_MINLOD_MIPS 3u
#define D12P_TEX_MINLOD_ROUNDS 4u
/* 每轮在输出缓冲里占的双字数：16 字节一段（原始视图的起点对齐）。 */
#define D12P_TEX_MINLOD_ROUND_DWORDS 4u
#define D12P_TEX_MINLOD_OUT (D12P_TEX_MINLOD_ROUNDS * D12P_TEX_MINLOD_ROUND_DWORDS)

/* 三级 mip 的颜色，与 cs_tex_minlod 的 Pack 同一字节次序（R 在最低字节）。 */
static const UINT32 d12p_tex_minlod_color[D12P_TEX_MINLOD_MIPS] = {
   0xff332211u,
   0xff665544u,
   0xff998877u,
};

/* 每轮两张 SRV 的资源值与所用的采样器（0：MinLOD 0，1：MinLOD 2）。 */
static const struct {
   float clamp[2];
   unsigned sampler;
} d12p_tex_minlod_rounds[D12P_TEX_MINLOD_ROUNDS] = {
   { { 0.0f, 1.0f }, 0u },
   { { 1.5f, 1.5f }, 0u },
   { { 0.0f, 1.0f }, 1u },
   { { 1.5f, 1.5f }, 1u },
};

static const float d12p_tex_minlod_sampler_min[2] = { 0.0f, 2.0f };

/* 一个组合的期望颜色：有效 LOD 取 max(资源值, 采样器值)；1.5 是第 1、2 级的
 * 各半混合（逐字节取平均，向下取整）。 */
static UINT32
d12p_tex_minlod_want(float clamp, float sampler_min, int *blend)
{
   const float lod = clamp > sampler_min ? clamp : sampler_min;
   UINT32 out = 0;

   *blend = 0;
   if (lod >= 2.0f)
      return d12p_tex_minlod_color[2];
   if (lod >= 1.0f && lod < 1.25f)
      return d12p_tex_minlod_color[1];
   if (lod < 1.0f)
      return d12p_tex_minlod_color[0];
   *blend = 1;
   for (unsigned k = 0; k < 4u; k++) {
      const UINT32 a = (d12p_tex_minlod_color[1] >> (8u * k)) & 0xffu;
      const UINT32 b = (d12p_tex_minlod_color[2] >> (8u * k)) & 0xffu;
      out |= ((a + b) / 2u) << (8u * k);
   }
   return out;
}

/* 逐字节比较，tol 是每个字节允许的差。 */
static int
d12p_tex_minlod_match(UINT32 got, UINT32 want, unsigned tol)
{
   for (unsigned k = 0; k < 4u; k++) {
      const int g = (int)((got >> (8u * k)) & 0xffu);
      const int w = (int)((want >> (8u * k)) & 0xffu);
      if (g - w > (int)tol || w - g > (int)tol)
         return 0;
   }
   return 1;
}

static void
d12p_tex_minlod(unsigned idx, ID3D12Device *dev)
{
   const struct d12p_pso_dxil sh = {
      "cs_tex_minlod", d12p_gsh_dxil_cs_tex_minlod, (unsigned)sizeof(d12p_gsh_dxil_cs_tex_minlod),
   };
   D3D12_FEATURE_DATA_ARCHITECTURE arch;
   D3D12_RESOURCE_DESC tdesc;
   D3D12_RESOURCE_ALLOCATION_INFO info;
   D3D12_HEAP_DESC hd;
   D3D12_DESCRIPTOR_RANGE1 ranges[3];
   D3D12_ROOT_PARAMETER1 params[3];
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12Heap *heap = NULL;
   ID3D12Resource *tex = NULL, *out = NULL, *rb = NULL;
   ID3D12DescriptorHeap *vheap = NULL, *sheap = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   D12P_COMPUTE_PASS pass;
   D12P_CMD_RUN exec;
   SIZE_T vcpu = 0, scpu = 0;
   UINT64 vgpu = 0, sgpu = 0;
   UINT vinc = 0, sinc = 0;
   const char *stage = "arch";
   const char *rs_stage = "serialize";
   HRESULT hr = S_OK, close_hr = E_FAIL;
   char why[320] = "";
   int ok = 1;

   memset(&pass, 0, sizeof(pass));
   memset(&exec, 0, sizeof(exec));
   memset(&arch, 0, sizeof(arch));
   hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_ARCHITECTURE, &arch, (UINT)sizeof(arch));
   printf("D12P-TEX a%u test=tex_minlod arch_hr=0x%08lx uma=%u\n", idx, (unsigned long)hr,
          (SUCCEEDED(hr) && arch.UMA) ? 1u : 0u);
   if (!SUCCEEDED(hr)) {
      printf("TEST tex_minlod  SKIP a%u arch_hr=0x%08lx\n", idx, (unsigned long)hr);
      return;
   }
   if (!arch.UMA) {
      printf("TEST tex_minlod  SKIP a%u uma=0\n", idx);
      return;
   }
   if (!d12p_pso_container_ok(&sh)) {
      d12p_test("tex_minlod", 0, "shader=cs_tex_minlod stage=container object=DXBC field=magic value=none");
      return;
   }

   /* 纹理：UMA 自定义堆（L0、WRITE_BACK）上的放置纹理，每级 mip 一种颜色。 */
   stage = "tex";
   d12p_tex_texture_desc(&tdesc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, D12P_TEX_MINLOD_W, D12P_TEX_MINLOD_W, 1,
                         (UINT16)D12P_TEX_MINLOD_MIPS, DXGI_FORMAT_R8G8B8A8_UNORM, 1, D3D12_RESOURCE_FLAG_NONE);
   memset(&info, 0, sizeof(info));
   ID3D12Device_GetResourceAllocationInfo(dev, &info, 0, 1, &tdesc);
   memset(&hd, 0, sizeof(hd));
   hd.SizeInBytes = info.SizeInBytes;
   hd.Properties.Type = D3D12_HEAP_TYPE_CUSTOM;
   hd.Properties.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_WRITE_BACK;
   hd.Properties.MemoryPoolPreference = D3D12_MEMORY_POOL_L0;
   hd.Properties.CreationNodeMask = 1;
   hd.Properties.VisibleNodeMask = 1;
   hd.Alignment = info.Alignment;
   hd.Flags = D3D12_HEAP_FLAG_NONE;
   hr = info.SizeInBytes == 0ull || info.SizeInBytes == 0xffffffffffffffffull
           ? E_FAIL
           : dev->lpVtbl->CreateHeap(dev, &hd, &IID_ID3D12Heap, (void **)&heap);
   if (SUCCEEDED(hr))
      hr = d12p_tex_placed_resource(dev, heap, 0, &tdesc, &tex);
   for (unsigned m = 0; SUCCEEDED(hr) && m < D12P_TEX_MINLOD_MIPS; m++) {
      UINT32 texels[D12P_TEX_MINLOD_W * D12P_TEX_MINLOD_W];
      const UINT w = D12P_TEX_MINLOD_W >> m;

      for (unsigned i = 0; i < D12P_TEX_MINLOD_W * D12P_TEX_MINLOD_W; i++)
         texels[i] = d12p_tex_minlod_color[m];
      hr = tex->lpVtbl->WriteToSubresource(tex, m, NULL, texels, w * 4u, w * w * 4u);
   }
   if (FAILED(hr) || tex == NULL)
      goto done;

   /* 输出缓冲与回读缓冲。 */
   stage = "buffers";
   hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, D12P_TEX_MINLOD_OUT * 4u,
                           D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, &out);
   if (SUCCEEDED(hr))
      hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, D12P_TEX_MINLOD_OUT * 4u, D3D12_RESOURCE_FLAG_NONE,
                              &rb);
   if (FAILED(hr) || out == NULL || rb == NULL)
      goto done;

   /* 描述符：每轮三个视图（t0、t1、u0），采样器堆两个采样器。 */
   stage = "descriptors";
   hr = d12p_bind_create(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, D12P_TEX_MINLOD_ROUNDS * 3u,
                         D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, &vheap);
   if (SUCCEEDED(hr))
      hr = d12p_bind_create(dev, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, 2u, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE,
                            &sheap);
   if (FAILED(hr) || vheap == NULL || sheap == NULL)
      goto done;
   d12p_bind_starts(vheap, &vcpu, &vgpu);
   d12p_bind_starts(sheap, &scpu, &sgpu);
   vinc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
   sinc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
   for (unsigned s = 0; s < 2u; s++) {
      D3D12_SAMPLER_DESC sd;
      D3D12_CPU_DESCRIPTOR_HANDLE h;

      memset(&sd, 0, sizeof(sd));
      sd.Filter = D3D12_FILTER_MIN_MAG_POINT_MIP_LINEAR;
      sd.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
      sd.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
      sd.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
      sd.MaxAnisotropy = 1;
      sd.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
      sd.MinLOD = d12p_tex_minlod_sampler_min[s];
      sd.MaxLOD = D3D12_FLOAT32_MAX;
      h.ptr = scpu + (SIZE_T)s * (SIZE_T)sinc;
      dev->lpVtbl->CreateSampler(dev, &sd, h);
   }
   for (unsigned r = 0; r < D12P_TEX_MINLOD_ROUNDS; r++) {
      for (unsigned v = 0; v < 2u; v++) {
         D3D12_SHADER_RESOURCE_VIEW_DESC srv;
         D3D12_CPU_DESCRIPTOR_HANDLE h;

         memset(&srv, 0, sizeof(srv));
         srv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
         srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
         srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
         srv.Texture2D.MostDetailedMip = 0;
         srv.Texture2D.MipLevels = D12P_TEX_MINLOD_MIPS;
         srv.Texture2D.ResourceMinLODClamp = d12p_tex_minlod_rounds[r].clamp[v];
         h.ptr = vcpu + (SIZE_T)(r * 3u + v) * (SIZE_T)vinc;
         dev->lpVtbl->CreateShaderResourceView(dev, tex, &srv, h);
      }
      {
         D3D12_UNORDERED_ACCESS_VIEW_DESC uav;
         D3D12_CPU_DESCRIPTOR_HANDLE h;

         memset(&uav, 0, sizeof(uav));
         uav.Format = DXGI_FORMAT_R32_TYPELESS;
         uav.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
         uav.Buffer.FirstElement = (UINT64)r * D12P_TEX_MINLOD_ROUND_DWORDS;
         uav.Buffer.NumElements = 2u;
         uav.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
         h.ptr = vcpu + (SIZE_T)(r * 3u + 2u) * (SIZE_T)vinc;
         dev->lpVtbl->CreateUnorderedAccessView(dev, out, NULL, &uav, h);
      }
   }
   hr = dev->lpVtbl->GetDeviceRemovedReason(dev);
   if (hr != S_OK)
      goto done;

   /* 根签名（与 -gsh 的 cs_tex_minlod 同形：t0..t1、u0、s0 各一张表）与管线状态。 */
   stage = "root_signature";
   memset(ranges, 0, sizeof(ranges));
   memset(params, 0, sizeof(params));
   memset(&ver, 0, sizeof(ver));
   ranges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
   ranges[0].NumDescriptors = 2;
   ranges[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
   ranges[1].NumDescriptors = 1;
   ranges[2].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER;
   ranges[2].NumDescriptors = 1;
   for (unsigned i = 0; i < 3u; i++) {
      params[i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
      params[i].DescriptorTable.NumDescriptorRanges = 1;
      params[i].DescriptorTable.pDescriptorRanges = &ranges[i];
      params[i].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
   }
   ver.Version = D3D_ROOT_SIGNATURE_VERSION_1_1;
   ver.Desc_1_1.NumParameters = 3;
   ver.Desc_1_1.pParameters = params;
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

   /* 录制四轮派发，一次提交。 */
   {
      ID3D12GraphicsCommandList *cl = pass.list;
      ID3D12DescriptorHeap *heaps[2] = { vheap, sheap };

      d12p_compute_transition(cl, out, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
      cl->lpVtbl->SetComputeRootSignature(cl, rs);
      cl->lpVtbl->SetPipelineState(cl, pso);
      cl->lpVtbl->SetDescriptorHeaps(cl, 2, heaps);
      for (unsigned r = 0; r < D12P_TEX_MINLOD_ROUNDS; r++) {
         cl->lpVtbl->SetComputeRootDescriptorTable(cl, 0, d12p_compute_gpu_slot(vgpu, r * 3u, vinc));
         cl->lpVtbl->SetComputeRootDescriptorTable(cl, 1, d12p_compute_gpu_slot(vgpu, r * 3u + 2u, vinc));
         cl->lpVtbl->SetComputeRootDescriptorTable(
            cl, 2, d12p_compute_gpu_slot(sgpu, d12p_tex_minlod_rounds[r].sampler, sinc));
         cl->lpVtbl->Dispatch(cl, 1, 1, 1);
      }
      d12p_compute_transition(cl, out, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
      cl->lpVtbl->CopyBufferRegion(cl, rb, 0, out, 0, D12P_TEX_MINLOD_OUT * 4u);
      close_hr = cl->lpVtbl->Close(cl);
      d12p_cmd_execute_wait(dev, pass.queue, cl, &exec);
   }
   stage = "run";
   if (FAILED(close_hr) || exec.wait != WAIT_OBJECT_0) {
      hr = FAILED(close_hr) ? close_hr : E_FAIL;
      goto done;
   }

   /* 读回比对，每个组合一行。 */
   {
      D3D12_RANGE all = { 0, D12P_TEX_MINLOD_OUT * 4u };
      D3D12_RANGE none = { 0, 0 };
      const UINT32 *p = NULL;

      stage = "read";
      hr = rb->lpVtbl->Map(rb, 0, &all, (void **)&p);
      if (FAILED(hr) || p == NULL)
         goto done;
      for (unsigned r = 0; r < D12P_TEX_MINLOD_ROUNDS; r++) {
         for (unsigned v = 0; v < 2u; v++) {
            const float clamp = d12p_tex_minlod_rounds[r].clamp[v];
            const float smin = d12p_tex_minlod_sampler_min[d12p_tex_minlod_rounds[r].sampler];
            int blend = 0;
            const UINT32 want = d12p_tex_minlod_want(clamp, smin, &blend);
            const UINT32 got = p[r * D12P_TEX_MINLOD_ROUND_DWORDS + v];
            const int match = d12p_tex_minlod_match(got, want, blend ? 2u : 0u);

            printf("D12P-TEX a%u test=tex_minlod round=%u view=%u ResourceMinLODClamp=%.2f MinLOD=%.0f "
                   "got=0x%08lx want=0x%08lx tol=%u %s\n",
                   idx, r, v, (double)clamp, (double)smin, (unsigned long)got, (unsigned long)want,
                   blend ? 2u : 0u, match ? "match" : "MISMATCH");
            if (!match && ok) {
               ok = 0;
               snprintf(why, sizeof(why),
                        "round=%u view=%u object=SRV field=ResourceMinLODClamp value=%.2f MinLOD=%.0f "
                        "got=0x%08lx want=0x%08lx",
                        r, v, (double)clamp, (double)smin, (unsigned long)got, (unsigned long)want);
            }
         }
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
      snprintf(why, sizeof(why), "stage=%s rs_stage=%s hr=0x%08lx object=%s field=HRESULT value=0x%08lx", stage,
               rs_stage, (unsigned long)hr, stage, (unsigned long)hr);
   }
   d12p_compute_pass_destroy(&pass);
   if (pso != NULL)   pso->lpVtbl->Release(pso);
   if (rs != NULL)    rs->lpVtbl->Release(rs);
   if (sheap != NULL) sheap->lpVtbl->Release(sheap);
   if (vheap != NULL) vheap->lpVtbl->Release(vheap);
   if (rb != NULL)    rb->lpVtbl->Release(rb);
   if (out != NULL)   out->lpVtbl->Release(out);
   if (tex != NULL)   tex->lpVtbl->Release(tex);
   if (heap != NULL)  heap->lpVtbl->Release(heap);
   d12p_test("tex_minlod", ok, ok ? "" : why);
}

/*
 * ---- tex_cast：可转换格式表 --------------------------------------------------
 * 四项核对运行时转出的可转换格式能力，以及表对清除、读回、坏表与压缩资源视图的
 * 影响。资源都用 ID3D12Device10::CreateCommittedResource3 建（与 -ebar 的写法
 * 相同），每次清除与拷回各走一张直接队列的命令列表。全部离屏。
 */

/* tex_cast_rtv 的纹理边长：64×64 的 R8G8B8A8_UNORM，回读缓冲的整面是 16384 字节 */
#define D12P_TEX_CAST_SIZE 64u

/* 运行时是否报告可转换格式：查询失败时 *hr 写返回值、*relaxed 写 0。返回 1 = 报告
 * 支持。后三项按这个回答决定运行还是打 SKIP。 */
static int
d12p_tex_cast_supported(ID3D12Device *dev, unsigned long *hr, unsigned *relaxed)
{
   D3D12_FEATURE_DATA_D3D12_OPTIONS12 opts;
   HRESULT qhr;

   memset(&opts, 0, sizeof(opts));
   qhr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS12, &opts, (UINT)sizeof(opts));
   *hr = (unsigned long)qhr;
   *relaxed = SUCCEEDED(qhr) ? (unsigned)opts.RelaxedFormatCastingSupported : 0u;
   return SUCCEEDED(qhr) && opts.RelaxedFormatCastingSupported != FALSE;
}

/* 后三项的前置：运行时不支持或查不到可转换格式时打一行 SKIP，返回 0 */
static int
d12p_tex_cast_gate(unsigned idx, ID3D12Device *dev, const char *test)
{
   unsigned long hr = 0ul;
   unsigned relaxed = 0u;

   if (d12p_tex_cast_supported(dev, &hr, &relaxed))
      return 1;
   if (FAILED((HRESULT)hr)) {
      char reason[64];

      snprintf(reason, sizeof(reason), "options12_hr=0x%08lx", hr);
      d12p_test_skip(test, idx, reason);
   } else {
      d12p_test_skip(test, idx, "relaxed_casting_0");
   }
   return 0;
}

/* tex_cast_caps：两个能力位都打印，RelaxedFormatCastingSupported 为 1 时通过 */
static void
d12p_tex_cast_caps(unsigned idx, ID3D12Device *dev)
{
   D3D12_FEATURE_DATA_D3D12_OPTIONS12 o12;
   D3D12_FEATURE_DATA_D3D12_OPTIONS3 o3;
   HRESULT o12hr, o3hr;
   char why[320] = "";

   memset(&o12, 0, sizeof(o12));
   memset(&o3, 0, sizeof(o3));
   o12hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS12, &o12, (UINT)sizeof(o12));
   o3hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS3, &o3, (UINT)sizeof(o3));
   printf("D12P-TEX a%u test=tex_cast_caps opt12_hr=0x%08lx relaxed=%u opt3_hr=0x%08lx fully_typed=%u\n", idx,
          (unsigned long)o12hr, SUCCEEDED(o12hr) ? (unsigned)o12.RelaxedFormatCastingSupported : 0u,
          (unsigned long)o3hr, SUCCEEDED(o3hr) ? (unsigned)o3.CastingFullyTypedFormatSupported : 0u);

   if (FAILED(o12hr))
      snprintf(why, sizeof(why),
               "object=D3D12_FEATURE_DATA_D3D12_OPTIONS12 field=RelaxedFormatCastingSupported hr=0x%08lx",
               (unsigned long)o12hr);
   else if (!o12.RelaxedFormatCastingSupported)
      snprintf(why, sizeof(why),
               "object=D3D12_FEATURE_DATA_D3D12_OPTIONS12 field=RelaxedFormatCastingSupported value=0");
   d12p_test("tex_cast_caps", why[0] == '\0', why);
}

/* 二维单采样纹理的资源描述（1 版，带初始布局的创建接口用） */
static void
d12p_tex_texture_desc1(D3D12_RESOURCE_DESC1 *desc, UINT64 width, UINT height, UINT16 mips, DXGI_FORMAT format,
                       D3D12_RESOURCE_FLAGS flags)
{
   memset(desc, 0, sizeof(*desc));
   desc->Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
   desc->Width = width;
   desc->Height = height;
   desc->DepthOrArraySize = 1;
   desc->MipLevels = mips;
   desc->Format = format;
   desc->SampleDesc.Count = 1;
   desc->Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
   desc->Flags = flags;
}

/* 默认堆上的提交资源，经 ID3D12Device10::CreateCommittedResource3 建：初始布局是
 * COMMON，可转换格式表按调用方给的数组。资源都从 COMMON 开始，之后按需要转换。 */
static HRESULT
d12p_tex_committed3(ID3D12Device10 *dev10, const D3D12_RESOURCE_DESC1 *desc, UINT num_formats,
                    const DXGI_FORMAT *formats, ID3D12Resource **out)
{
   D3D12_HEAP_PROPERTIES props;

   memset(&props, 0, sizeof(props));
   props.Type = D3D12_HEAP_TYPE_DEFAULT;
   props.CreationNodeMask = 1;
   props.VisibleNodeMask = 1;
   *out = NULL;
   return dev10->lpVtbl->CreateCommittedResource3(dev10, &props, D3D12_HEAP_FLAG_NONE, desc,
                                                  D3D12_BARRIER_LAYOUT_COMMON, NULL, NULL, num_formats,
                                                  formats, &IID_ID3D12Resource, (void **)out);
}

/* 一种视图格式的清除值与期望字节，内存次序。整数格式的清除值按数值转换（运行时的
 * ColorRGBA 是浮点；电脑实测按位型给会得到数值 1.3e-28，转换后是 0），因此整数分量
 * 写成对应的浮点值，由运行时换成整数。 */
static void
d12p_tex_cast_clear(DXGI_FORMAT format, FLOAT color[4], unsigned char want[4])
{
   if (format == DXGI_FORMAT_R32_UINT) {
      color[0] = (FLOAT)0x11223340u;
      color[1] = 0.0f;
      color[2] = 0.0f;
      color[3] = 0.0f;
      want[0] = 0x40u;
      want[1] = 0x33u;
      want[2] = 0x22u;
      want[3] = 0x11u;
   } else if (format == DXGI_FORMAT_R8G8B8A8_UINT) {
      color[0] = 1.0f;
      color[1] = 2.0f;
      color[2] = 3.0f;
      color[3] = 4.0f;
      want[0] = 1u;
      want[1] = 2u;
      want[2] = 3u;
      want[3] = 4u;
   } else {
      color[0] = 1.0f;
      color[1] = 0.25f;
      color[2] = 0.75f;
      color[3] = 0.0f;
      want[0] = 0xffu;
      want[1] = 0x40u;
      want[2] = 0xbfu;
      want[3] = 0x00u;
   }
}

/* 一次清除与读回：按 view 格式建 RTV、清除、拷进回读缓冲，整面 64×64 逐像素与期望
 * 字节比对。*state 是这张纹理当前的资源状态，返回后是 COPY_SOURCE。返回 1 = 清除、
 * 拷贝与比对全部成功；失败时 why 写第一处原因。 */
static int
d12p_tex_cast_clear_read(unsigned idx, ID3D12Device *dev, const char *list, ID3D12Resource *tex,
                         ID3D12Resource *rb, const D3D12_PLACED_SUBRESOURCE_FOOTPRINT *fp,
                         ID3D12DescriptorHeap *rtv_heap, DXGI_FORMAT view, D3D12_RESOURCE_STATES *state,
                         char *why, size_t whysz)
{
   D12P_COMPUTE_PASS pass;
   D12P_CMD_RUN exec;
   D3D12_RENDER_TARGET_VIEW_DESC rtvd;
   D3D12_TEXTURE_COPY_LOCATION dst, src;
   D3D12_RANGE all, none;
   D3D12_CPU_DESCRIPTOR_HANDLE rtv;
   FLOAT color[4];
   unsigned char want[4];
   unsigned char first[4] = { 0u, 0u, 0u, 0u };
   const unsigned char *p = NULL;
   void *mapped = NULL;
   UINT64 bad = (UINT64)D12P_TEX_CAST_SIZE * D12P_TEX_CAST_SIZE;
   UINT inc;
   HRESULT hr, close_hr;
   int ok = 1;

   d12p_tex_cast_clear(view, color, want);
   memset(&rtvd, 0, sizeof(rtvd));
   rtvd.Format = view;
   rtvd.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
   rtvd.Texture2D.MipSlice = 0;
   rtvd.Texture2D.PlaneSlice = 0;
   inc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
   rtv = d12p_tex_desc_slot(rtv_heap, 0, inc);
   dev->lpVtbl->CreateRenderTargetView(dev, tex, &rtvd, rtv);

   memset(&pass, 0, sizeof(pass));
   hr = d12p_compute_pass_create(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &pass);
   if (SUCCEEDED(hr) && pass.list != NULL) {
      ID3D12GraphicsCommandList *cl = pass.list;

      d12p_compute_transition(cl, tex, *state, D3D12_RESOURCE_STATE_RENDER_TARGET);
      cl->lpVtbl->ClearRenderTargetView(cl, rtv, color, 0, NULL);
      d12p_compute_transition(cl, tex, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
      *state = D3D12_RESOURCE_STATE_COPY_SOURCE;
      memset(&dst, 0, sizeof(dst));
      dst.pResource = rb;
      dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
      dst.PlacedFootprint = *fp;
      memset(&src, 0, sizeof(src));
      src.pResource = tex;
      src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
      src.SubresourceIndex = 0;
      cl->lpVtbl->CopyTextureRegion(cl, &dst, 0, 0, 0, &src, NULL);

      memset(&exec, 0, sizeof(exec));
      exec.wait = WAIT_FAILED;
      close_hr = cl->lpVtbl->Close(cl);
      d12p_cmd_execute_wait(dev, pass.queue, cl, &exec);
      if (FAILED(close_hr))
         hr = close_hr;
      else if (exec.wait != WAIT_OBJECT_0)
         hr = E_FAIL;
   }

   all.Begin = 0;
   all.End = (SIZE_T)(fp->Offset + (UINT64)fp->Footprint.RowPitch * fp->Footprint.Height);
   none.Begin = 0;
   none.End = 0;
   if (SUCCEEDED(hr))
      hr = rb->lpVtbl->Map(rb, 0, &all, &mapped);
   if (SUCCEEDED(hr) && mapped != NULL) {
      p = (const unsigned char *)mapped;
      memcpy(first, p + fp->Offset, 4);
      bad = 0ull;
      for (UINT y = 0; y < fp->Footprint.Height; y++) {
         for (UINT x = 0; x < D12P_TEX_CAST_SIZE; x++) {
            const unsigned char *q = p + fp->Offset + (UINT64)y * fp->Footprint.RowPitch + (UINT64)x * 4u;

            if (q[0] != want[0] || q[1] != want[1] || q[2] != want[2] || q[3] != want[3])
               bad++;
         }
      }
      rb->lpVtbl->Unmap(rb, 0, &none);
   }

   printf("D12P-TEX a%u test=tex_cast_rtv list=%s view=%s bytes=%02x %02x %02x %02x bad=%llu\n", idx, list,
          d12p_tex_format_name(view), first[0], first[1], first[2], first[3], (unsigned long long)bad);

   if (FAILED(hr)) {
      if (why[0] == '\0')
         snprintf(why, whysz, "object=resource list=%s field=view value=%s hr=0x%08lx bad=%llu", list,
                  d12p_tex_format_name(view), (unsigned long)hr, (unsigned long long)bad);
      ok = 0;
   } else if (bad != 0ull) {
      if (why[0] == '\0')
         snprintf(why, whysz,
                  "object=readback list=%s field=bytes value=%02x %02x %02x %02x want=%02x %02x %02x %02x "
                  "bad=%llu",
                  list, first[0], first[1], first[2], first[3], want[0], want[1], want[2], want[3],
                  (unsigned long long)bad);
      ok = 0;
   }

   d12p_compute_pass_destroy(&pass);
   return ok;
}

/* tex_cast_rtv：三张 64×64 的 R8G8B8A8_UNORM 渲染目标，各带一张可转换格式表；按
 * 表内每个格式清除并读回，再按资源格式清一次。每一行是 64×64 整面与期望字节的比对。 */
static void
d12p_tex_cast_rtv(unsigned idx, ID3D12Device *dev)
{
   static const struct {
      const char *list;
      DXGI_FORMAT views[2];
      unsigned nviews;
   } cases[3] = {
      { "r32", { DXGI_FORMAT_R32_UINT, DXGI_FORMAT_UNKNOWN }, 1u },
      { "uint", { DXGI_FORMAT_R8G8B8A8_UINT, DXGI_FORMAT_UNKNOWN }, 1u },
      { "both", { DXGI_FORMAT_R8G8B8A8_UINT, DXGI_FORMAT_R32_UINT }, 2u },
   };
   ID3D12Device10 *dev10 = NULL;
   ID3D12DescriptorHeap *rtv_heap = NULL;
   HRESULT qhr, hhr;
   char why[320] = "";
   int ok = 1;

   if (!d12p_tex_cast_gate(idx, dev, "tex_cast_rtv"))
      return;

   qhr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D12Device10, (void **)&dev10);
   if (FAILED(qhr) || dev10 == NULL) {
      snprintf(why, sizeof(why), "object=ID3D12Device10 field=QueryInterface hr=0x%08lx", (unsigned long)qhr);
      d12p_test("tex_cast_rtv", 0, why);
      return;
   }
   hhr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, &rtv_heap);
   if (FAILED(hhr) || rtv_heap == NULL) {
      snprintf(why, sizeof(why), "object=rtv_heap field=CreateDescriptorHeap hr=0x%08lx", (unsigned long)hhr);
      d12p_test("tex_cast_rtv", 0, why);
      dev10->lpVtbl->Release(dev10);
      return;
   }

   for (unsigned k = 0; k < 3u; k++) {
      D3D12_RESOURCE_DESC1 desc1;
      D3D12_RESOURCE_DESC desc;
      D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp;
      D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
      ID3D12Resource *tex = NULL, *rb = NULL;
      UINT rows = 0;
      UINT64 total = 0ull;
      HRESULT chr, rhr;

      d12p_tex_texture_desc1(&desc1, D12P_TEX_CAST_SIZE, D12P_TEX_CAST_SIZE, 1, DXGI_FORMAT_R8G8B8A8_UNORM,
                             D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
      chr = d12p_tex_committed3(dev10, &desc1, cases[k].nviews, cases[k].views, &tex);
      printf("D12P-TEX a%u test=tex_cast_rtv list=%s resource_hr=0x%08lx formats=%u\n", idx, cases[k].list,
             (unsigned long)chr, cases[k].nviews);
      if (FAILED(chr) || tex == NULL) {
         ok = 0;
         if (why[0] == '\0')
            snprintf(why, sizeof(why), "object=resource list=%s field=pCastableFormats hr=0x%08lx",
                     cases[k].list, (unsigned long)chr);
         if (tex != NULL)
            tex->lpVtbl->Release(tex);
         continue;
      }

      d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, D12P_TEX_CAST_SIZE, D12P_TEX_CAST_SIZE, 1, 1,
                            DXGI_FORMAT_R8G8B8A8_UNORM, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
      memset(&fp, 0, sizeof(fp));
      dev->lpVtbl->GetCopyableFootprints(dev, &desc, 0, 1, 0, &fp, &rows, NULL, &total);
      rhr = total > 0ull ? d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, total, D3D12_RESOURCE_FLAG_NONE, &rb)
                         : E_FAIL;
      printf("D12P-TEX a%u test=tex_cast_rtv list=%s readback_hr=0x%08lx row_pitch=%u rows=%u total=%llu\n", idx,
             cases[k].list, (unsigned long)rhr, fp.Footprint.RowPitch, rows, (unsigned long long)total);
      if (FAILED(rhr) || rb == NULL) {
         ok = 0;
         if (why[0] == '\0')
            snprintf(why, sizeof(why), "object=readback list=%s field=SizeInBytes value=%llu hr=0x%08lx",
                     cases[k].list, (unsigned long long)total, (unsigned long)rhr);
      } else {
         for (unsigned v = 0; v < cases[k].nviews; v++) {
            if (!d12p_tex_cast_clear_read(idx, dev, cases[k].list, tex, rb, &fp, rtv_heap, cases[k].views[v], &state,
                                          why, sizeof(why)))
               ok = 0;
         }
         if (!d12p_tex_cast_clear_read(idx, dev, cases[k].list, tex, rb, &fp, rtv_heap, DXGI_FORMAT_R8G8B8A8_UNORM,
                                       &state, why, sizeof(why)))
            ok = 0;
      }

      if (rb != NULL)
         rb->lpVtbl->Release(rb);
      tex->lpVtbl->Release(tex);
   }

   rtv_heap->lpVtbl->Release(rtv_heap);
   dev10->lpVtbl->Release(dev10);
   d12p_test("tex_cast_rtv", ok, ok ? "" : why);
}

/* tex_cast_bad：R8G8B8A8_UNORM 带表 {R16_UINT}，元素的字节数与资源格式不同，建立
 * 须回 E_INVALIDARG。 */
static void
d12p_tex_cast_bad(unsigned idx, ID3D12Device *dev)
{
   DXGI_FORMAT list[1] = { DXGI_FORMAT_R16_UINT };
   D3D12_RESOURCE_DESC1 desc;
   ID3D12Device10 *dev10 = NULL;
   ID3D12Resource *tex = NULL;
   HRESULT qhr, chr;
   char why[320] = "";

   if (!d12p_tex_cast_gate(idx, dev, "tex_cast_bad"))
      return;

   qhr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D12Device10, (void **)&dev10);
   if (FAILED(qhr) || dev10 == NULL) {
      snprintf(why, sizeof(why), "object=ID3D12Device10 field=QueryInterface hr=0x%08lx", (unsigned long)qhr);
      d12p_test("tex_cast_bad", 0, why);
      return;
   }

   d12p_tex_texture_desc1(&desc, D12P_TEX_CAST_SIZE, D12P_TEX_CAST_SIZE, 1, DXGI_FORMAT_R8G8B8A8_UNORM,
                          D3D12_RESOURCE_FLAG_NONE);
   chr = d12p_tex_committed3(dev10, &desc, 1u, list, &tex);
   printf("D12P-TEX a%u test=tex_cast_bad format=R8G8B8A8_UNORM list=R16_UINT hr=0x%08lx\n", idx,
          (unsigned long)chr);
   if (chr != E_INVALIDARG)
      snprintf(why, sizeof(why),
               "object=resource Format=%u (R8G8B8A8_UNORM) field=pCastableFormats[0] value=%u (R16_UINT) "
               "hr=0x%08lx want=0x%08lx",
               (unsigned)DXGI_FORMAT_R8G8B8A8_UNORM, (unsigned)DXGI_FORMAT_R16_UINT, (unsigned long)chr,
               (unsigned long)E_INVALIDARG);
   if (tex != NULL)
      tex->lpVtbl->Release(tex);
   dev10->lpVtbl->Release(dev10);
   d12p_test("tex_cast_bad", why[0] == '\0', why);
}

/* tex_cast_bc：BC1_UNORM 256×256 带表 {R32G32_UINT}，建成后建一个 R32G32_UINT 的
 * SRV（一级 mip），设备未移除为通过。着色器读回不在本项。 */
static void
d12p_tex_cast_bc(unsigned idx, ID3D12Device *dev)
{
   DXGI_FORMAT list[1] = { DXGI_FORMAT_R32G32_UINT };
   D3D12_RESOURCE_DESC1 desc;
   D3D12_SHADER_RESOURCE_VIEW_DESC srv;
   ID3D12Device10 *dev10 = NULL;
   ID3D12DescriptorHeap *heap = NULL;
   ID3D12Resource *tex = NULL;
   HRESULT qhr, chr, hhr, removed = E_FAIL;
   UINT inc = 0;
   char why[320] = "";

   if (!d12p_tex_cast_gate(idx, dev, "tex_cast_bc"))
      return;

   qhr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D12Device10, (void **)&dev10);
   if (FAILED(qhr) || dev10 == NULL) {
      snprintf(why, sizeof(why), "object=ID3D12Device10 field=QueryInterface hr=0x%08lx", (unsigned long)qhr);
      d12p_test("tex_cast_bc", 0, why);
      return;
   }

   d12p_tex_texture_desc1(&desc, 256, 256, 1, DXGI_FORMAT_BC1_UNORM, D3D12_RESOURCE_FLAG_NONE);
   chr = d12p_tex_committed3(dev10, &desc, 1u, list, &tex);
   hhr = SUCCEEDED(chr) && tex != NULL
            ? d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE,
                                 &heap)
            : E_FAIL;
   if (SUCCEEDED(hhr) && heap != NULL) {
      inc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
      memset(&srv, 0, sizeof(srv));
      srv.Format = DXGI_FORMAT_R32G32_UINT;
      srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
      srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
      srv.Texture2D.MostDetailedMip = 0;
      srv.Texture2D.MipLevels = 1;
      srv.Texture2D.PlaneSlice = 0;
      if (inc != 0)
         dev->lpVtbl->CreateShaderResourceView(dev, tex, &srv, d12p_tex_desc_slot(heap, 0, inc));
   }
   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   printf("D12P-TEX a%u test=tex_cast_bc format=BC1_UNORM list=R32G32_UINT srv=R32G32_UINT hr=0x%08lx "
          "srv_heap_hr=0x%08lx removed=0x%08lx\n",
          idx, (unsigned long)chr, (unsigned long)hhr, (unsigned long)removed);

   if (FAILED(chr) || tex == NULL)
      snprintf(why, sizeof(why), "object=resource Format=%u (BC1_UNORM) field=pCastableFormats[0] value=%u "
                                "(R32G32_UINT) hr=0x%08lx",
               (unsigned)DXGI_FORMAT_BC1_UNORM, (unsigned)DXGI_FORMAT_R32G32_UINT, (unsigned long)chr);
   else if (FAILED(hhr) || heap == NULL || inc == 0)
      snprintf(why, sizeof(why), "object=srv_heap field=CreateDescriptorHeap hr=0x%08lx increment=%u",
               (unsigned long)hhr, inc);
   else if (removed != S_OK)
      snprintf(why, sizeof(why), "object=device field=GetDeviceRemovedReason value=0x%08lx", (unsigned long)removed);

   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   if (tex != NULL)
      tex->lpVtbl->Release(tex);
   dev10->lpVtbl->Release(dev10);
   d12p_test("tex_cast_bc", why[0] == '\0', why);
}

/* -tex 的前置：查最高功能等级。请求 12_0、11_0 与两个核心级，取能支持的最高一个。
 * 等级查询失败时无法判断运行时收不收纹理资源，子测试与建不成设备同样按 SKIP 处理；
 * 等级低于 11_0 时子测试打 SKIP 与等级。返回 1 = 运行子测试。 */
static int
d12p_tex_gate(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   const HRESULT flhr = ctx->caps.fl_hr;
   const unsigned max_fl = ctx->caps.max_fl;

   (void)dev;
   printf("D12P-TEX a%u test=feature_levels hr=0x%08lx max=0x%x\n", idx, (unsigned long)flhr, max_fl);
   if (!SUCCEEDED(flhr)) {
      d12p_tex_skip(idx, (unsigned long)flhr);
      return 0;
   }
   if (max_fl < (unsigned)D3D_FEATURE_LEVEL_11_0) {
      d12p_tex_skip_level(idx, max_fl);
      return 0;
   }
   return 1;
}

/* -tex 的子测试，按运行次序 */
static const D12P_SUBTEST d12p_tex_tests[] = {
   { "tex_fmt", d12p_tex_fmt, NULL },
   { "tex_alloc", d12p_tex_alloc, NULL },
   { "tex_create", d12p_tex_create, NULL },
   { "tex_placed", d12p_tex_placed, NULL },
   { "tex_msaa", d12p_tex_msaa, NULL },
   { "tex_cpu", d12p_tex_cpu, NULL },
   { "tex_cpu_shapes", d12p_tex_cpu_shapes, NULL },
   { "tex_loop", d12p_tex_loop, NULL },
   { "tex_views", d12p_tex_views, NULL },
   { "tex_sampler", d12p_tex_sampler, NULL },
   { "tex_minlod", d12p_tex_minlod, NULL },
   { "tex_cast_caps", d12p_tex_cast_caps, NULL },
   { "tex_cast_rtv", d12p_tex_cast_rtv, NULL },
   { "tex_cast_bad", d12p_tex_cast_bad, NULL },
   { "tex_cast_bc", d12p_tex_cast_bc, NULL },
};
static const D12P_GROUP d12p_tex_group = {
   d12p_tex_tests, (unsigned)(sizeof(d12p_tex_tests) / sizeof(d12p_tex_tests[0])), d12p_tex_gate,
};

#endif
