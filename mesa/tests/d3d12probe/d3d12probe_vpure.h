/*
 * d3d12probe_vpure.h —— D3D12 视频组的纯逻辑与 -vpure 的核对项（模块文档
 * docs\video\testing\d3d12probe-video\）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：VID-TEST-D12V
 *
 * 本文件是 d3d12probe.c 的一部分，在 d3d12probe_video.h 之前被包含，不单独编译。
 * 这里的函数只做计算：不调系统接口、不分配内存、不写输出。视频组（d3d12probe_video.h
 * 与各组的头）与不访问 GPU 的组 -vpure 调用同一份函数，-vpure 的每一项按固定输入核对
 * 一个函数的输出。核对函数把读数与第一处不符写进调用方给的缓冲，由 -vpure 的运行函数
 * 打印。
 *
 * 依赖：SDK 的 d3d12video.h（解码 profile 的 GUID 与能力结构），图形探针共用的适配器选法
 * mesa\tests\common\adapterpick.h（本驱动适配器的判别），以及 vdecprobe 的纯逻辑头与向量头
 * （-vdec 的码流解析、DXVA 填写与期望；包含次序照 vdecprobe_test.c）。vdecprobe_av1dec.h 只取
 * 定义 VDECPROBE_AV1DEC_PURE 后的纯逻辑段（AV1 码流的遍历 Vpda1Walk），寄存器库的部分不展开。
 * vencprobe_core.h 是编码探针的纯逻辑头（-venc 的源图样、PSNR 与 PSNR 下限）。vdecprobe_vp.h 只取
 * 定义 VDECPROBE_VP_PURE 后的纯逻辑段（-vproc 的图样块色、颜色矩阵、块中心、坐标逆变换与滤镜）。
 */
#ifndef D3D12PROBE_VPURE_H
#define D3D12PROBE_VPURE_H

#include <d3d12video.h> /* D3D12_VIDEO_DECODE_PROFILE_* 与 D3D12_FEATURE_DATA_VIDEO_*；initguid.h 已在 d3d12probe.c 开头 */
#include "../common/adapterpick.h"
#include "../vdecprobe/vdecprobe_h264.h"         /* H.264：参数集、片头、POC、DPB 与 DXVA */
#include "../vdecprobe/vdecprobe_vp9.h"          /* VP9：非压缩头与 DXVA */
#include "../vdecprobe/vdecprobe_hevc.h"         /* HEVC：表面池上限 */
#include "../vdecprobe/vdecprobe_vectors.h"      /* H.264 向量与逐帧 CRC32 */
#include "../vdecprobe/vdecprobe_vp9_vectors.h"  /* VP9 向量与逐帧 CRC32 */
#include "../vdecprobe/vdecprobe_hevc_vectors.h" /* HEVC 向量：预填的 DXVA 与逐帧 CRC32 */
#define VDECPROBE_AV1DEC_PURE
#include "../vdecprobe/vdecprobe_av1dec.h" /* AV1：vdecprobe_av1.h、八段向量与 Vpda1Walk */
#undef VDECPROBE_AV1DEC_PURE
#include "../vencprobe/vencprobe_core.h" /* 编码：源图样 VpcFillFrame、VpcPsnr 与 PSNR 下限 */
/* 视频处理：图样块色、颜色矩阵、块中心、坐标逆变换与滤镜。纯逻辑段另有半浮点、10 位 RGB 与线性光三个
 * 换算，供解码探针 R10G10B10A2 与半浮点输出的两项用；-vproc 的输出只有 B8G8R8A8 与 NV12，用不到它们，
 * clang 的未用函数警告在这一处关掉。 */
#define VDECPROBE_VP_PURE
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#endif
#include "../vdecprobe/vdecprobe_vp.h"
#if defined(__clang__)
#pragma clang diagnostic pop
#endif
#undef VDECPROBE_VP_PURE
/* 一致性码流的建段、逐帧准备与共用的帧循环（-via d3d12，d3d12probe_vconf.h）：包含次序照 vdecprobe_test.c。
 * vdecprobe_conffile.h 只取定义 VDECPROBE_CONFFILE_PURE 后的纯逻辑段（建段、结论与两种输出行；四种格式的建段在伞头
 * 原处包含的 vdecprobe_confbuild.h），过库的一段（伞头在 PURE 之外包含的 vdecprobe_confscan.h）不展开；它的旧格式与 JPEG 建段要用 vdecprobe_vp8.h、vdecprobe_jpeg.h 的纯逻辑段，两头要先包含（写法与
 * d3d12probe_vleg.h 相同，那里再包含时由包含保护跳过）。这几个头的
 * 函数大多只有 -via d3d12 一处用到，其余（扫描、旧格式与 JPEG 的建段）在本程序里不调用，clang 的未用函数
 * 警告在这一处关掉。 */
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#endif
#include "../vdecprobe/vdecprobe_conf.h"
#include "../vdecprobe/vdecprobe_confseq.h"
#include "../vdecprobe/vdecprobe_webm.h"
#define VDECPROBE_VP8_PURE
#include "../vdecprobe/vdecprobe_vp8.h"
#undef VDECPROBE_VP8_PURE
/* 与 d3d12probe_vleg.h 同样带 WIC 参照一段：头有包含保护，第一次包含决定编入哪几段，-vdecjpeg 要用 WIC 参照 */
#define VDECPROBE_JPEG_PURE
#define VDECPROBE_JPEG_WIC
#include "../vdecprobe/vdecprobe_jpeg.h"
#undef VDECPROBE_JPEG_WIC
#undef VDECPROBE_JPEG_PURE
#define VDECPROBE_CONFFILE_PURE
#include "../vdecprobe/vdecprobe_conffile.h"
#undef VDECPROBE_CONFFILE_PURE
#include "../vdecprobe/vdecprobe_confrun.h"
#if defined(__clang__)
#pragma clang diagnostic pop
#endif

/* ---- -expect-* 的六个开关 ----------------------------------------------------
 * 下标固定：解码三个、编码三个（含 H.264 长期参考）。取值 D12V_EXPECT_NONE（没给）、0（off）、1（on）。 */
enum {
   D12V_EXP_H264 = 0, /* -expect-h264：H.264 解码 */
   D12V_EXP_HEVC,     /* -expect-hevc：HEVC Main 与 Main10 解码 */
   D12V_EXP_AV1,      /* -expect-av1：AV1 profile 0 解码 */
   D12V_EXP_H264E,    /* -expect-h264e：H.264 编码 */
   D12V_EXP_HEVCE,    /* -expect-hevce：HEVC 编码 */
   D12V_EXP_H264LTR,  /* -expect-h264ltr：H.264 长期参考（VideoEncodeH264Ltr） */
   D12V_EXP_N,
   /* 解码计划里没有开关的格式：报不报由所在视频单元决定（d3d12probe_video.h 的
    * d12v_plan_expect，规则同公共层 VideoCaps.h 的 CodecNodeAvailable）。 */
   D12V_EXP_UNIT_VDPU381 = -2, /* VP9：VDPU381 有节点，且 VIDEO_STATE 的 VideoEnable 与 Running 为 1 */
   D12V_EXP_UNIT_VDPU121 = -3, /* 四种 MPEG 与 VP8：VDPU121 有节点 */
   D12V_EXP_UNIT_RKJPEGD = -4, /* MJPEG 与 JPEG：RKJPEGD 有节点 */
   D12V_EXP_NEVER = -5         /* MPEG-1：D3D12 没有定义，本驱动在 D3D12 一侧始终不报告 */
};
#define D12V_EXPECT_NONE (-1)

/* -expect-* 对"报没报"的判定结果 */
typedef enum {
   D12V_JUDGE_PASS = 0, /* 与开关一致，这一格式不再往下核 */
   D12V_JUDGE_FAIL,     /* 与开关不一致 */
   D12V_JUDGE_CHECK,    /* 报出且没给开关：照常核这一格式的各项 */
   D12V_JUDGE_SKIP      /* 没报出且没给开关：无从核对 */
} D12V_JUDGE;

/* 按"报没报"与 -expect-* 的取值判定。报出时 on 为 PASS、off 为 FAIL、没给为 CHECK；
 * 没报出时 on 为 FAIL、off 为 PASS、没给为 SKIP。PASS 与 CHECK 的区别：给了 on 时
 * 只核"报了"这一条，调用方仍可照常核其它字段；没给开关时只在报出的格式上核。 */
static D12V_JUDGE
d12v_pure_expect(int reported, int expect)
{
   if (reported)
      return expect == 1 ? D12V_JUDGE_PASS : expect == 0 ? D12V_JUDGE_FAIL : D12V_JUDGE_CHECK;
   return expect == 1 ? D12V_JUDGE_FAIL : expect == 0 ? D12V_JUDGE_PASS : D12V_JUDGE_SKIP;
}

static const char *
d12v_pure_judge_name(D12V_JUDGE j)
{
   switch (j) {
   case D12V_JUDGE_PASS:
      return "pass";
   case D12V_JUDGE_FAIL:
      return "fail";
   case D12V_JUDGE_CHECK:
      return "check";
   default:
      return "skip";
   }
}

/* ---- 本驱动的适配器 ----------------------------------------------------------
 * 规则取图形探针共用的选法（adapterpick.h 的 adpick_select）：适配器类型查询成功时，
 * 间接显示设备与不支持渲染的适配器不算；再要求说明里含 RK3588（不分大小写）且厂商号
 * 是 0x50434b52。开发板上间接显示驱动（虚拟显示器）的适配器说明与厂商号与 GPU 相同，
 * 只靠类型位排除。类型查询失败时只按说明与厂商号判。desc 为空指针时按空说明处理。 */
static int
d12v_pure_own_adapter(const char *desc, uint32_t vendor, int type_query_ok, uint32_t type_bits)
{
   adpick_adapter a;
   adpick_result r;

   memset(&a, 0, sizeof(a));
   memset(&r, 0, sizeof(r));
   a.desc = desc != NULL ? desc : "";
   a.vendor_id = vendor;
   a.type_query_ok = type_query_ok;
   a.type_bits = type_bits;
   adpick_select(&a, 1, &r);
   return r.chosen == 0;
}

/* ---- -Luid <高>:<低> ---------------------------------------------------------
 * 两段都是十六进制，可带 0x 或 0X 前缀，每段 1～8 位有效数字（前导 0 不限）。缺冒号、
 * 有一段为空或含非十六进制字符时返回 0。写法与 -caps 打印的 luid=<高>:<低> 相同。 */
static int
d12v_pure_hex32(const char *s, size_t len, uint32_t *out)
{
   uint64_t v = 0;
   size_t i = 0;

   if (len >= 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
      s += 2;
      len -= 2;
   }
   if (len == 0)
      return 0;
   for (i = 0; i < len; i++) {
      const char c = s[i];
      unsigned d;

      if (c >= '0' && c <= '9')
         d = (unsigned)(c - '0');
      else if (c >= 'a' && c <= 'f')
         d = (unsigned)(c - 'a' + 10);
      else if (c >= 'A' && c <= 'F')
         d = (unsigned)(c - 'A' + 10);
      else
         return 0;
      v = (v << 4) | d;
      if (v > 0xffffffffull)
         return 0;
   }
   *out = (uint32_t)v;
   return 1;
}

static int
d12v_pure_parse_luid(const char *s, uint32_t *high, uint32_t *low)
{
   const char *colon = s != NULL ? strchr(s, ':') : NULL;
   uint32_t h = 0, l = 0;

   if (colon == NULL)
      return 0;
   if (!d12v_pure_hex32(s, (size_t)(colon - s), &h) || !d12v_pure_hex32(colon + 1, strlen(colon + 1), &l))
      return 0;
   *high = h;
   *low = l;
   return 1;
}

/* ---- 解码 profile 的名字 -----------------------------------------------------
 * SDK d3d12video.h 的 D3D12_VIDEO_DECODE_PROFILE_* 全表，明细行按名字打印；不在表里的
 * GUID 由调用方按原文打印。 */
typedef struct D12V_PROFILE_NAME {
   const GUID *guid;
   const char *name;
} D12V_PROFILE_NAME;

/* D3D12 没有单独的 MPEG-1 profile：本驱动在 D3D12 一侧不报告它（公共层 VideoCaps.h 的
 * ProfilePlanForD3d12；报告时新的 D3D12 运行时不返回视频设备），D3D11 一侧仍报告。值按 SDK um\d3d11.h 的 D3D11_DECODER_PROFILE_MPEG1_VLD 本地固化。 */
static const GUID d12v_profile_mpeg1_vld = { 0x6f3ec719u, 0x3735u, 0x42ccu,
                                             { 0x80u, 0x63u, 0x65u, 0xccu, 0x3cu, 0xb3u, 0x66u, 0x16u } };

static const D12V_PROFILE_NAME d12v_profile_names[] = {
   { &D3D12_VIDEO_DECODE_PROFILE_MPEG2, "MPEG2" },
   { &D3D12_VIDEO_DECODE_PROFILE_MPEG1_AND_MPEG2, "MPEG1_AND_MPEG2" },
   { &D3D12_VIDEO_DECODE_PROFILE_H264, "H264" },
   { &D3D12_VIDEO_DECODE_PROFILE_H264_STEREO_PROGRESSIVE, "H264_STEREO_PROGRESSIVE" },
   { &D3D12_VIDEO_DECODE_PROFILE_H264_STEREO, "H264_STEREO" },
   { &D3D12_VIDEO_DECODE_PROFILE_H264_MULTIVIEW, "H264_MULTIVIEW" },
   { &D3D12_VIDEO_DECODE_PROFILE_VC1, "VC1" },
   { &D3D12_VIDEO_DECODE_PROFILE_VC1_D2010, "VC1_D2010" },
   { &d12v_profile_mpeg1_vld, "MPEG1_VLD" },
   { &D3D12_VIDEO_DECODE_PROFILE_MPEG4PT2_SIMPLE, "MPEG4PT2_SIMPLE" },
   { &D3D12_VIDEO_DECODE_PROFILE_MPEG4PT2_ADVSIMPLE_NOGMC, "MPEG4PT2_ADVSIMPLE_NOGMC" },
   { &D3D12_VIDEO_DECODE_PROFILE_HEVC_MAIN, "HEVC_MAIN" },
   { &D3D12_VIDEO_DECODE_PROFILE_HEVC_MAIN10, "HEVC_MAIN10" },
   { &D3D12_VIDEO_DECODE_PROFILE_HEVC_MONOCHROME, "HEVC_MONOCHROME" },
   { &D3D12_VIDEO_DECODE_PROFILE_HEVC_MONOCHROME10, "HEVC_MONOCHROME10" },
   { &D3D12_VIDEO_DECODE_PROFILE_HEVC_MAIN12, "HEVC_MAIN12" },
   { &D3D12_VIDEO_DECODE_PROFILE_HEVC_MAIN10_422, "HEVC_MAIN10_422" },
   { &D3D12_VIDEO_DECODE_PROFILE_HEVC_MAIN12_422, "HEVC_MAIN12_422" },
   { &D3D12_VIDEO_DECODE_PROFILE_HEVC_MAIN_444, "HEVC_MAIN_444" },
   { &D3D12_VIDEO_DECODE_PROFILE_HEVC_MAIN10_EXT, "HEVC_MAIN10_EXT" },
   { &D3D12_VIDEO_DECODE_PROFILE_HEVC_MAIN10_444, "HEVC_MAIN10_444" },
   { &D3D12_VIDEO_DECODE_PROFILE_HEVC_MAIN12_444, "HEVC_MAIN12_444" },
   { &D3D12_VIDEO_DECODE_PROFILE_HEVC_MAIN16, "HEVC_MAIN16" },
   { &D3D12_VIDEO_DECODE_PROFILE_VP9, "VP9" },
   { &D3D12_VIDEO_DECODE_PROFILE_VP9_10BIT_PROFILE2, "VP9_10BIT_PROFILE2" },
   { &D3D12_VIDEO_DECODE_PROFILE_VP8, "VP8" },
   { &D3D12_VIDEO_DECODE_PROFILE_AV1_PROFILE0, "AV1_PROFILE0" },
   { &D3D12_VIDEO_DECODE_PROFILE_AV1_PROFILE1, "AV1_PROFILE1" },
   { &D3D12_VIDEO_DECODE_PROFILE_AV1_PROFILE2, "AV1_PROFILE2" },
   { &D3D12_VIDEO_DECODE_PROFILE_AV1_12BIT_PROFILE2, "AV1_12BIT_PROFILE2" },
   { &D3D12_VIDEO_DECODE_PROFILE_AV1_12BIT_PROFILE2_420, "AV1_12BIT_PROFILE2_420" },
   { &D3D12_VIDEO_DECODE_PROFILE_MJPEG_VLD_420, "MJPEG_VLD_420" },
   { &D3D12_VIDEO_DECODE_PROFILE_MJPEG_VLD_422, "MJPEG_VLD_422" },
   { &D3D12_VIDEO_DECODE_PROFILE_MJPEG_VLD_444, "MJPEG_VLD_444" },
   { &D3D12_VIDEO_DECODE_PROFILE_MJPEG_VLD_4444, "MJPEG_VLD_4444" },
   { &D3D12_VIDEO_DECODE_PROFILE_JPEG_VLD_420, "JPEG_VLD_420" },
   { &D3D12_VIDEO_DECODE_PROFILE_JPEG_VLD_422, "JPEG_VLD_422" },
   { &D3D12_VIDEO_DECODE_PROFILE_JPEG_VLD_444, "JPEG_VLD_444" },
};

static int
d12v_pure_guid_eq(const GUID *a, const GUID *b)
{
   return memcmp(a, b, sizeof(GUID)) == 0;
}

/* 认得的 profile 返回名字，认不出返回 NULL */
static const char *
d12v_pure_profile_name(const GUID *g)
{
   for (size_t i = 0; i < sizeof(d12v_profile_names) / sizeof(d12v_profile_names[0]); i++)
      if (d12v_pure_guid_eq(g, d12v_profile_names[i].guid))
         return d12v_profile_names[i].name;
   return NULL;
}

/* 一个视频格式的短名（明细行用）；不在表里的写 NULL，调用方打印格式号 */
static const char *
d12v_pure_format_name(DXGI_FORMAT f)
{
   switch (f) {
   case DXGI_FORMAT_NV12:
      return "NV12";
   case DXGI_FORMAT_P010:
      return "P010";
   case DXGI_FORMAT_P016:
      return "P016";
   case DXGI_FORMAT_YUY2:
      return "YUY2";
   case DXGI_FORMAT_AYUV:
      return "AYUV";
   case DXGI_FORMAT_Y210:
      return "Y210";
   case DXGI_FORMAT_Y410:
      return "Y410";
   case DXGI_FORMAT_420_OPAQUE:
      return "420_OPAQUE";
   case DXGI_FORMAT_B8G8R8A8_UNORM:
      return "B8G8R8A8_UNORM";
   case DXGI_FORMAT_R8G8B8A8_UNORM:
      return "R8G8B8A8_UNORM";
   case DXGI_FORMAT_R10G10B10A2_UNORM:
      return "R10G10B10A2_UNORM";
   case DXGI_FORMAT_R16G16B16A16_FLOAT:
      return "R16G16B16A16_FLOAT";
   default:
      return NULL;
   }
}

/* ---- 本驱动的解码 profile 与输出格式 -----------------------------------------
 * 与 D3D11 视频解码同一份计划（公共层 src\rockchip\vcore\VideoCaps.h 的 PROFILE_TABLE）：
 * 十八个 profile、二十二个 profile/格式对。D3D11 的 DXVA GUID 与 D3D12 的
 * D3D12_VIDEO_DECODE_PROFILE_* 取值相同；D3D12 没有 MPEG-1 的具名 profile，那一行取
 * DXVA_ModeMPEG1_VLD 的 GUID，期望为不报告（D12V_EXP_NEVER）。expect 是决定这一格式是否应报告的 -expect-* 下标，没有开关的格式
 * 写所在视频单元（D12V_EXP_UNIT_*）。MJPEG 与 JPEG 的 4:2:2 两行另收 YUY2。 */
typedef struct D12V_DECODE_PLAN {
   const GUID *profile;
   DXGI_FORMAT format;
   int expect; /* D12V_EXP_H264 / _HEVC / _AV1，或 D12V_EXP_UNIT_* */
} D12V_DECODE_PLAN;

static const D12V_DECODE_PLAN d12v_decode_plan[] = {
   { &D3D12_VIDEO_DECODE_PROFILE_H264, DXGI_FORMAT_NV12, D12V_EXP_H264 },
   { &D3D12_VIDEO_DECODE_PROFILE_H264, DXGI_FORMAT_P010, D12V_EXP_H264 },
   { &D3D12_VIDEO_DECODE_PROFILE_HEVC_MAIN, DXGI_FORMAT_NV12, D12V_EXP_HEVC },
   { &D3D12_VIDEO_DECODE_PROFILE_HEVC_MAIN10, DXGI_FORMAT_P010, D12V_EXP_HEVC },
   { &D3D12_VIDEO_DECODE_PROFILE_VP9, DXGI_FORMAT_NV12, D12V_EXP_UNIT_VDPU381 },
   { &D3D12_VIDEO_DECODE_PROFILE_VP9_10BIT_PROFILE2, DXGI_FORMAT_P010, D12V_EXP_UNIT_VDPU381 },
   { &D3D12_VIDEO_DECODE_PROFILE_AV1_PROFILE0, DXGI_FORMAT_NV12, D12V_EXP_AV1 },
   { &D3D12_VIDEO_DECODE_PROFILE_AV1_PROFILE0, DXGI_FORMAT_P010, D12V_EXP_AV1 },
   { &D3D12_VIDEO_DECODE_PROFILE_MPEG2, DXGI_FORMAT_NV12, D12V_EXP_UNIT_VDPU121 },
   { &d12v_profile_mpeg1_vld, DXGI_FORMAT_NV12, D12V_EXP_NEVER },
   { &D3D12_VIDEO_DECODE_PROFILE_MPEG1_AND_MPEG2, DXGI_FORMAT_NV12, D12V_EXP_UNIT_VDPU121 },
   { &D3D12_VIDEO_DECODE_PROFILE_MPEG4PT2_SIMPLE, DXGI_FORMAT_NV12, D12V_EXP_UNIT_VDPU121 },
   { &D3D12_VIDEO_DECODE_PROFILE_MPEG4PT2_ADVSIMPLE_NOGMC, DXGI_FORMAT_NV12, D12V_EXP_UNIT_VDPU121 },
   { &D3D12_VIDEO_DECODE_PROFILE_VP8, DXGI_FORMAT_NV12, D12V_EXP_UNIT_VDPU121 },
   { &D3D12_VIDEO_DECODE_PROFILE_MJPEG_VLD_420, DXGI_FORMAT_NV12, D12V_EXP_UNIT_RKJPEGD },
   { &D3D12_VIDEO_DECODE_PROFILE_MJPEG_VLD_422, DXGI_FORMAT_NV12, D12V_EXP_UNIT_RKJPEGD },
   { &D3D12_VIDEO_DECODE_PROFILE_MJPEG_VLD_422, DXGI_FORMAT_YUY2, D12V_EXP_UNIT_RKJPEGD },
   { &D3D12_VIDEO_DECODE_PROFILE_MJPEG_VLD_444, DXGI_FORMAT_NV12, D12V_EXP_UNIT_RKJPEGD },
   { &D3D12_VIDEO_DECODE_PROFILE_JPEG_VLD_420, DXGI_FORMAT_NV12, D12V_EXP_UNIT_RKJPEGD },
   { &D3D12_VIDEO_DECODE_PROFILE_JPEG_VLD_422, DXGI_FORMAT_NV12, D12V_EXP_UNIT_RKJPEGD },
   { &D3D12_VIDEO_DECODE_PROFILE_JPEG_VLD_422, DXGI_FORMAT_YUY2, D12V_EXP_UNIT_RKJPEGD },
   { &D3D12_VIDEO_DECODE_PROFILE_JPEG_VLD_444, DXGI_FORMAT_NV12, D12V_EXP_UNIT_RKJPEGD },
};
#define D12V_DECODE_PLAN_N ((unsigned)(sizeof(d12v_decode_plan) / sizeof(d12v_decode_plan[0])))

/* 计划里 (profile, format) 一对的下标；不在计划里返回 -1。 */
static int
d12v_pure_plan_find(const GUID *profile, DXGI_FORMAT format)
{
   for (unsigned i = 0; i < D12V_DECODE_PLAN_N; i++)
      if (d12v_pure_guid_eq(profile, d12v_decode_plan[i].profile) &&
          format == d12v_decode_plan[i].format)
         return (int)i;
   return -1;
}

/* 计划里不同 profile 的个数 */
static unsigned
d12v_pure_plan_profiles(void)
{
   unsigned n = 0;

   for (unsigned i = 0; i < D12V_DECODE_PLAN_N; i++) {
      int seen = 0;

      for (unsigned j = 0; j < i && !seen; j++)
         seen = d12v_pure_guid_eq(d12v_decode_plan[i].profile, d12v_decode_plan[j].profile);
      if (!seen)
         n++;
   }
   return n;
}

/* -vcaps 记下本驱动报出的 profile/格式对（按计划下标记）。reported 的长度取计划的行数：
 * 长度小于计划行数时，计划末几行的标记会越界写到其后的计数与名单上。 */
typedef struct D12V_DECODE_SEEN {
   int reported[D12V_DECODE_PLAN_N]; /* 计划下标 → 是否报出 */
   unsigned unplanned;               /* 计划外的 profile/格式对的个数 */
   char unplanned_list[256];         /* 它们的名字（装不下时带截断标记） */
} D12V_DECODE_SEEN;

/* 记下驱动报出的一对：在计划里的置 reported 并返回 1；不在计划里的计数加一并返回 0，
 * 名单由调用方追加。格式按原值比：计划里没有 DXGI_FORMAT_UNKNOWN 的行，驱动报
 * DXGI_FORMAT_UNKNOWN 时记为计划外。 */
static int
d12v_pure_seen_mark(D12V_DECODE_SEEN *seen, const GUID *profile, DXGI_FORMAT format)
{
   const int plan = d12v_pure_plan_find(profile, format);

   if (plan >= 0) {
      seen->reported[plan] = 1;
      return 1;
   }
   seen->unplanned++;
   return 0;
}

/* 是 AV1 的 profile：解码能力另在 64×64 上查一次（AV1 的最小尺寸项） */
static int
d12v_pure_profile_is_av1(const GUID *g)
{
   return d12v_pure_guid_eq(g, &D3D12_VIDEO_DECODE_PROFILE_AV1_PROFILE0) ||
          d12v_pure_guid_eq(g, &D3D12_VIDEO_DECODE_PROFILE_AV1_PROFILE1) ||
          d12v_pure_guid_eq(g, &D3D12_VIDEO_DECODE_PROFILE_AV1_PROFILE2) ||
          d12v_pure_guid_eq(g, &D3D12_VIDEO_DECODE_PROFILE_AV1_12BIT_PROFILE2) ||
          d12v_pure_guid_eq(g, &D3D12_VIDEO_DECODE_PROFILE_AV1_12BIT_PROFILE2_420);
}

/* ---- 能力查询的"报不支持" ----------------------------------------------------
 * 本驱动不做的能力（运动估计、扩展命令、受保护资源、解码转换、解码直方图）有两种合规的
 * 回答：查询返回 S_OK 且支持位为 0；或查询返回下面几种表示"不支持"的错误码。通用项按
 * 这条判"查询给了回答"，本驱动的取值另按支持位判。 */
static int
d12v_pure_hr_unsupported(HRESULT hr)
{
   return hr == E_INVALIDARG || hr == E_NOTIMPL || hr == (HRESULT)0x887A0004L /* DXGI_ERROR_UNSUPPORTED */;
}

/* ---- 本驱动适配器上视频架构 IOCoherent 的期望 --------------------------------
 * 本驱动内核（driver/gem.c）将包括 READBACK / WRITE_BACK 在内的全部 CPU 可见堆均按
 * MmWriteCombined 写合并映射（无 CPU 缓存），三个架构实体对设备视频表第 46 类
 * （D3D12DDICAPS_TYPE_VIDEO_0098_ARCHITECTURE）均返回 IOCoherent = TRUE，以使
 * Chromium/Edge 在原生 ARM64 进程下以 READBACK 堆作码流与解析缓冲时通过 D3D12Core.dll
 * 校验；D3D12Core.dll 对 x64 进程不调用驱动并直接写入 IOCoherent = TRUE。因此全部
 * (进程机器码, 宿主机器码) 组合均期望返回 1。 */
static int
d12v_pure_arch_iocoherent(USHORT proc_machine, USHORT host_machine)
{
   (void)proc_machine;
   (void)host_machine;
   return 1;
}

/* ---- 编码的 level ------------------------------------------------------------
 * D3D12_VIDEO_ENCODER_LEVELS_H264 与 _HEVC 的枚举值是表的下标 [SDK: um\d3d12video.h 的两个
 * 枚举]。H.264 的 level_idc 按 H.264 表 A-1 的写法（1b 在 Main、High 档次下写 11，与 1.1 相同）；
 * HEVC 的 general_level_idc 是 level 的 30 倍。 */
static const unsigned char d12v_h264_level_idc[20] = { 10, 11, 11, 12, 13, 20, 21, 22, 30, 31,
                                                       32, 40, 41, 42, 50, 51, 52, 60, 61, 62 };
static const unsigned char d12v_hevc_level_idc[13] = { 30, 60, 63, 90, 93, 120, 123, 150, 153, 156, 180, 183, 186 };

/* 枚举 → level_idc；枚举越界时返回 0 */
static unsigned
d12v_pure_h264_level_idc(unsigned e)
{
   return e < 20u ? d12v_h264_level_idc[e] : 0u;
}

static unsigned
d12v_pure_hevc_level_idc(unsigned e)
{
   return e < 13u ? d12v_hevc_level_idc[e] : 0u;
}

/* H.264 表 A-1 的 MaxMBPS（宏块/秒）与 MaxFS（宏块），下标同枚举 */
static const uint32_t d12v_h264_max_mbps[20] = { 1485,   1485,   3000,   6000,   11880,   11880,   19800,
                                                 20250,  40500,  108000, 216000, 245760,  245760,  522240,
                                                 589824, 983040, 2073600, 4177920, 8355840, 16711680 };
static const uint32_t d12v_h264_max_fs[20] = { 99,   99,   396,   396,   396,   396,   792,    1620,   1620,   3600,
                                               5120, 8192, 8192,  8704,  22080, 36864, 36864, 139264, 139264, 139264 };
/* HEVC 表 A.8 的 MaxLumaPs（样点）与表 A.9 Main 档次的 MaxLumaSr（样点/秒），下标同枚举 */
static const uint32_t d12v_hevc_max_ps[13] = { 36864,   122880,  245760,  552960,   983040,   2228224, 2228224,
                                               8912896, 8912896, 8912896, 35651584, 35651584, 35651584 };
static const uint64_t d12v_hevc_max_sr[13] = { 552960ull,     3686400ull,    7372800ull,    16588800ull,  33177600ull,
                                               66846720ull,   133693440ull,  267386880ull,  534773760ull, 1069547520ull,
                                               1069547520ull, 2139095040ull, 4278190080ull };

/* 编码 w×h、帧率 fps_num/fps_den 所需的最小 H.264 level 枚举（不取 1b）；都不够时返回 -1。
 * 条件：宏块数不超过 MaxFS，宏块数×帧率不超过 MaxMBPS，宽、高的宏块数都不超过 sqrt(8×MaxFS)。 */
static int
d12v_pure_h264_min_level(uint32_t w, uint32_t h, uint32_t fps_num, uint32_t fps_den)
{
   const uint64_t wm = (w + 15u) / 16u, hm = (h + 15u) / 16u, mbs = wm * hm;

   for (unsigned e = 0; e < 20u; e++) {
      const uint64_t fs = d12v_h264_max_fs[e];

      if (e == 1u)
         continue;
      if (mbs <= fs && mbs * fps_num <= (uint64_t)d12v_h264_max_mbps[e] * fps_den && wm * wm <= 8u * fs &&
          hm * hm <= 8u * fs)
         return (int)e;
   }
   return -1;
}

/* HEVC 同上（Main 档次）：宽高先按最小 CU 8 对齐；样点数不超过 MaxLumaPs，样点数×帧率不超过
 * MaxLumaSr，宽、高都不超过 sqrt(8×MaxLumaPs)。 */
static int
d12v_pure_hevc_min_level(uint32_t w, uint32_t h, uint32_t fps_num, uint32_t fps_den)
{
   const uint64_t cw = (w + 7u) / 8u * 8u, ch = (h + 7u) / 8u * 8u, ps = cw * ch;

   for (unsigned e = 0; e < 13u; e++) {
      const uint64_t mps = d12v_hevc_max_ps[e];

      if (ps <= mps && ps * fps_num <= d12v_hevc_max_sr[e] * fps_den && cw * cw <= 8u * mps && ch * ch <= 8u * mps)
         return (int)e;
   }
   return -1;
}

/* 编码的 codec 与 profile 名（明细行用） */
static const char *
d12v_pure_enc_codec_name(unsigned codec)
{
   return codec == 0u ? "H264" : codec == 1u ? "HEVC" : codec == 2u ? "AV1" : "?";
}

static const char *
d12v_pure_enc_profile_name(unsigned codec, unsigned profile)
{
   static const char *const h264[] = { "MAIN", "HIGH", "HIGH_10" };
   static const char *const hevc[] = { "MAIN", "MAIN10", "MAIN12", "MAIN10_422", "MAIN12_422", "MAIN_444", "MAIN10_444",
                                       "MAIN12_444", "MAIN16_444" };

   if (codec == 0u && profile < 3u)
      return h264[profile];
   if (codec == 1u && profile < 9u)
      return hevc[profile];
   return "?";
}

/* ---- 本驱动的编码能力 ----------------------------------------------------------
 * -vcaps 的编码两项在本驱动的适配器上逐项核这张表（D3D12 视频的设计中能力查询的编码各行）。
 * level 写枚举值。SubregionBlockPixelsSize：H.264 是宏块 16；HEVC 是 8，因为 mesa 写 HEVC SPS
 * 的编码宽高是 align(宽高, SubregionBlockPixelsSize)，硬件按 8 对齐编，报更大的值时 1080 行的
 * SPS 会写成 1088。QPMapRegionPixelsSize 两种标准都是 16（H.264 按宏块，HEVC 以 16×16 为
 * 输入粒度；VEPU580 的 QP 项由 16×16 的图换算到 CTU 内的各级编码单元）。
 * suggested_level 是 1920×1080、30/1 时 ENCODER_SUPPORT1 应建议的 level。 */
typedef struct D12V_ENC_OWN {
   const char *codec;
   unsigned min_level, max_level;
   unsigned min_w, min_h, max_w, max_h, w_mult, h_mult;
   unsigned max_subregions, subregion_block, qpmap_block, suggested_level;
   unsigned l0_p, l1_b, dpb, ltr;
} D12V_ENC_OWN;

static const D12V_ENC_OWN d12v_enc_own[2] = {
   { "H264", 0u, 16u, 64u, 64u, 4096u, 2304u, 2u, 2u, 1u, 16u, 16u, 11u, 1u, 0u, 1u, 0u },
   { "HEVC", 0u, 10u, 64u, 64u, 4096u, 2304u, 2u, 2u, 1u, 8u, 16u, 5u, 1u, 0u, 1u, 0u },
};

/* 按 -expect-h264ltr 计算本驱动对 MaxDPBCapacity 与 MaxLongTermReferences 的期望值：
 * H.264 报 dpb=2、ltr=1（VideoEncodeH264Ltr 缺省开），只有显式给 off（ltr_expect == 0，
 * 适配器键里写了非 1 的值）才回到 dpb=1、ltr=0；没给这个开关时按驱动的缺省值算，这样不带
 * 参数的 -vcaps 核到的就是缺省设置下应用看到的那一组答复。HEVC 恒为 dpb=1、ltr=0
 * （与 d12v_enc_own 基线一致）。 */
static void
d12v_pure_h264_ltr_caps(int h264, int ltr_expect, unsigned *dpb, unsigned *ltr)
{
   if (h264 && ltr_expect != 0) {
      *dpb = 2u;
      *ltr = 1u;
   } else {
      *dpb = 1u;
      *ltr = 0u;
   }
}

/* 核对一条 Annex B H.264 片 NAL 里的 LTR 参考列表修改与 MMCO（ITU-T H.264 7.3.3.1 / 7.3.3.3）。
 * 仅解析片头前 64 字节去防竞争后的 RBSP，零分配。
 *   expect_idr != 0：要求 IDR（nal_type=5、nal_ref_idc>0、long_term_reference_flag=1）。
 *   expect_idr == 0：要求 P 参考片（nal_type=1、nal_ref_idc>0），ref_pic_list_modification_l0 含
 *     单条 {idc=2, long_term_pic_num=expect_l0_ltpn}（expect_l0_ltpn >= 0 时核对），
 *     且当 expect_mmco_l1t1 != 0 时 adaptive_ref_pic_marking_mode_flag=1 且 MMCO 为 [4:1, 6:0]。
 * 通过返回 1，不符返回 0 并把字段与期望/实际写入 why。 */
static int
d12v_pure_h264_check_ltr_slice(const uint8_t *nal, size_t len, unsigned log2_fn_m4, unsigned poc_type,
                               unsigned log2_poc_m4, int expect_idr, int expect_l0_ltpn, int expect_mmco_l1t1,
                               char *why, size_t why_n)
{
   uint8_t rbsp[64];
   size_t off = 0, ebsp_len, rbsp_len = 0;
   VPH_BITS r;
   uint8_t hdr;
   uint32_t ref_idc, nal_type, slice_type;

   if (nal == NULL || len < 5u) {
      snprintf(why, why_n, "field=nal expected>=5 actual=%zu", len);
      return 0;
   }
   if (nal[0] == 0u && nal[1] == 0u && nal[2] == 0u && nal[3] == 1u)
      off = 4u;
   else if (nal[0] == 0u && nal[1] == 0u && nal[2] == 1u)
      off = 3u;
   else {
      snprintf(why, why_n, "field=start_code expected=00000001 actual=%02x%02x%02x%02x", nal[0], nal[1], nal[2], nal[3]);
      return 0;
   }
   if (off + 2u > len) {
      snprintf(why, why_n, "field=nal_header expected>=%zu actual=%zu", off + 2u, len);
      return 0;
   }
   hdr = nal[off];
   ref_idc = (hdr >> 5) & 3u;
   nal_type = hdr & 0x1Fu;
   if (expect_idr) {
      if (nal_type != 5u || ref_idc == 0u) {
         snprintf(why, why_n, "field=nal_hdr expected=IDR(type=5,ref>0) actual=(type=%u,ref=%u)", nal_type, ref_idc);
         return 0;
      }
   } else {
      if (nal_type != 1u || ref_idc == 0u) {
         snprintf(why, why_n, "field=nal_hdr expected=P(type=1,ref>0) actual=(type=%u,ref=%u)", nal_type, ref_idc);
         return 0;
      }
   }
   ebsp_len = len - (off + 1u);
   if (ebsp_len > sizeof(rbsp))
      ebsp_len = sizeof(rbsp);
   if (VphUnescape(nal + off + 1u, ebsp_len, rbsp, sizeof(rbsp), &rbsp_len) != VPH_OK) {
      snprintf(why, why_n, "field=rbsp expected=unescape_ok actual=err");
      return 0;
   }
   VphBitsInit(&r, rbsp, rbsp_len);
   (void)VphReadUe(&r); /* first_mb_in_slice */
   slice_type = VphReadUe(&r);
   (void)VphReadUe(&r); /* pic_parameter_set_id */
   (void)VphReadBits(&r, log2_fn_m4 + 4u); /* frame_num */
   if (nal_type == 5u)
      (void)VphReadUe(&r); /* idr_pic_id */
   if (poc_type == 0u)
      (void)VphReadBits(&r, log2_poc_m4 + 4u); /* pic_order_cnt_lsb */
   if (r.Err != VPH_OK) {
      snprintf(why, why_n, "field=slice_header expected=ok actual=err(%d)", r.Err);
      return 0;
   }
   if (slice_type == 0u || slice_type == 5u) {
      const uint32_t ovr = VphReadBits(&r, 1u);
      const uint32_t mod_flag = (ovr != 0u ? ((void)VphReadUe(&r), VphReadBits(&r, 1u)) : VphReadBits(&r, 1u));
      uint32_t mod_count = 0u, got_idc = 0u, got_num = 0u;

      if (mod_flag != 0u) {
         for (;;) {
            const uint32_t idc = VphReadUe(&r);
            if (r.Err != VPH_OK || idc == 3u)
               break;
            if (idc > 2u) {
               snprintf(why, why_n, "field=modification_of_pic_nums_idc expected<=2 actual=%u", idc);
               return 0;
            }
            {
               const uint32_t num = VphReadUe(&r);
               if (mod_count == 0u) {
                  got_idc = idc;
                  got_num = num;
               }
               mod_count++;
            }
         }
      }
      if (r.Err != VPH_OK) {
         snprintf(why, why_n, "field=ref_pic_list_modification expected=ok actual=err(%d)", r.Err);
         return 0;
      }
      if (expect_l0_ltpn >= 0) {
         if (mod_flag != 1u || mod_count != 1u || got_idc != 2u || got_num != (uint32_t)expect_l0_ltpn) {
            snprintf(why, why_n, "field=l0_mod expected=(flag=1,cnt=1,idc=2,ltpn=%d) actual=(flag=%u,cnt=%u,idc=%u,num=%u)",
                     expect_l0_ltpn, mod_flag, mod_count, got_idc, got_num);
            return 0;
         }
      }
   }
   if (nal_type == 5u) {
      const uint32_t no_out = VphReadBits(&r, 1u);
      const uint32_t ltr_flag = VphReadBits(&r, 1u);

      if (r.Err != VPH_OK) {
         snprintf(why, why_n, "field=idr_marking expected=ok actual=err(%d)", r.Err);
         return 0;
      }
      if (no_out != 0u || ltr_flag != 1u) {
         snprintf(why, why_n, "field=idr_marking expected=(no_out=0,ltr=1) actual=(no_out=%u,ltr=%u)", no_out, ltr_flag);
         return 0;
      }
   } else {
      const uint32_t adaptive = VphReadBits(&r, 1u);
      uint32_t ops[4] = { 0 }, params[4] = { 0 }, cnt = 0u;

      if (adaptive != 0u) {
         for (;;) {
            const uint32_t op = VphReadUe(&r);
            uint32_t p = 0u;
            if (r.Err != VPH_OK || op == 0u)
               break;
            if (op == 1u || op == 2u || op == 4u || op == 6u)
               p = VphReadUe(&r);
            else if (op == 3u) {
               p = VphReadUe(&r);
               (void)VphReadUe(&r);
            } else if (op > 6u) {
               snprintf(why, why_n, "field=mmco.op expected<=6 actual=%u", op);
               return 0;
            }
            if (cnt < 4u) {
               ops[cnt] = op;
               params[cnt] = p;
            }
            cnt++;
         }
      }
      if (r.Err != VPH_OK) {
         snprintf(why, why_n, "field=dec_ref_pic_marking expected=ok actual=err(%d)", r.Err);
         return 0;
      }
      if (expect_mmco_l1t1) {
         if (adaptive != 1u || cnt != 2u || ops[0] != 4u || params[0] != 1u || ops[1] != 6u || params[1] != 0u) {
            snprintf(why, why_n,
                     "field=mmco expected=(adaptive=1,cnt=2,[4:1,6:0]) actual=(adaptive=%u,cnt=%u,[%u:%u,%u:%u])",
                     adaptive, cnt, ops[0], params[0], ops[1], params[1]);
            return 0;
         }
      }
   }
   return 1;
}

/* ---- 解码：子资源号、表面号与输出的比对 ---------------------------------------
 * 平面格式（NV12、P010）的每个平面是一个子资源，号按 D3D12CalcSubresource 的式子：
 * MipSlice + ArraySlice × MipLevels + PlaneSlice × MipLevels × ArraySize [SDK: um\d3d12.h 的
 * D3D12CalcSubresource]。解码输出给平面 0 的号。 */
static UINT
d12v_pure_subresource(UINT mip, UINT slice, UINT plane, UINT mip_levels, UINT array_size)
{
   return mip + slice * mip_levels + plane * mip_levels * array_size;
}

/* 解码输出纹理的宽高：色度下采样的格式要求宽（与高）是下采样块的倍数，建纹理时向上取整，
 * 解码区域仍按码流尺寸。NV12、P010 的块是 2×2，YUY2 是 2×1；其余格式不取整
 * [参考: ext-src/D3D12TranslationLayer/src/FormatDescImpl.cpp:536-541 的 WidthAlignment、
 * HeightAlignment 两列]。奇数宽高的 NV12 纹理 CreateCommittedResource 回 E_INVALIDARG
 * （开发板实测：VP8 的 175×143 码流）。 */
static void
d12v_pure_tex_size(DXGI_FORMAT fmt, UINT w, UINT h, UINT *tw, UINT *th)
{
   const int sub_x = fmt == DXGI_FORMAT_NV12 || fmt == DXGI_FORMAT_P010 || fmt == DXGI_FORMAT_YUY2;
   const int sub_y = fmt == DXGI_FORMAT_NV12 || fmt == DXGI_FORMAT_P010;

   *tw = sub_x ? (w + 1u) & ~1u : w;
   *th = sub_y ? (h + 1u) & ~1u : h;
}

/* ---- -via d3d12：一致性码流经 D3D12 解码的纯逻辑 -------------------------------
 * d3d12probe_vconf.h 的后端与 -vpure 的 vpure_vconf_* 三项共用。 */

/* 帧循环选的解码 profile 与输出格式（vdecprobe_confrun.h 的 VCR_DXVA_*、VCR_FMT_*）到 D3D12 的 profile GUID
 * 与 DXGI_FORMAT。六个 GUID 与 DXVA 的同名 GUID 相同 [SDK: um\d3d12video.h 的 D3D12_VIDEO_DECODE_PROFILE_*]。
 * AV1 profile 0 按位深取 NV12 或 P010；表外的取值返回 0。 */
static int
d12v_pure_vconf_profile(uint32_t dxva, uint32_t format, GUID *profile, DXGI_FORMAT *fmt)
{
   const DXGI_FORMAT out = format == VCR_FMT_P010 ? DXGI_FORMAT_P010 : DXGI_FORMAT_NV12;

   if (format != VCR_FMT_NV12 && format != VCR_FMT_P010)
      return 0;
   switch (dxva) {
   case VCR_DXVA_H264:
      *profile = D3D12_VIDEO_DECODE_PROFILE_H264;
      break;
   case VCR_DXVA_HEVC_MAIN:
      *profile = D3D12_VIDEO_DECODE_PROFILE_HEVC_MAIN;
      break;
   case VCR_DXVA_HEVC_MAIN10:
      *profile = D3D12_VIDEO_DECODE_PROFILE_HEVC_MAIN10;
      break;
   case VCR_DXVA_VP9_P0:
      *profile = D3D12_VIDEO_DECODE_PROFILE_VP9;
      break;
   case VCR_DXVA_VP9_P2_10:
      *profile = D3D12_VIDEO_DECODE_PROFILE_VP9_10BIT_PROFILE2;
      break;
   case VCR_DXVA_AV1_P0:
      *profile = D3D12_VIDEO_DECODE_PROFILE_AV1_PROFILE0;
      break;
   default:
      return 0;
   }
   *fmt = out;
   return 1;
}

/* 别家显卡的小尺寸护栏：不是本驱动的适配器（own 为 0）上，子段的解码宽或高小于 196 时不建任何对象，返回 0 并
 * 在 why 写原因；本驱动的适配器上不设护栏。196 的出处：电脑实测 NVIDIA GeForce RTX 4070 SUPER 在 66×66、
 * 160×90 建解码器堆时设备被移除，能建堆的最小一段是 196×196（docs\video\testing\d3d12probe-video\testing.md
 * 的 -vdec 电脑读数）；开发板实测本驱动 66×66、160×90 都能解。 */
#define D12V_VCONF_GUARD_MIN 196u
static int
d12v_pure_vconf_guard(uint32_t width, uint32_t height, int own, char *why, size_t cap)
{
   if (own || (width >= D12V_VCONF_GUARD_MIN && height >= D12V_VCONF_GUARD_MIN))
      return 1;
   snprintf(why, cap, "%ux%u is below %u on an adapter that is not this driver's (creating a decoder heap at 66x66 "
                      "and 160x90 removed the device on another vendor's GPU)",
            (unsigned)width, (unsigned)height, (unsigned)D12V_VCONF_GUARD_MIN);
   return 0;
}

/* 码流缓冲的大小：子段最大一帧的字节数按 D3D12_VIDEO_DECODE_MIN_BITSTREAM_OFFSET_ALIGNMENT（256）向上取整，
 * 至少 256。每帧从偏移 0 放。 */
static UINT64
d12v_pure_vconf_stream_cap(uint32_t max_frame_bytes)
{
   const UINT64 a = (UINT64)D3D12_VIDEO_DECODE_MIN_BITSTREAM_OFFSET_ALIGNMENT;
   const UINT64 n = max_frame_bytes == 0u ? 1u : (UINT64)max_frame_bytes;

   return (n + a - 1u) / a * a;
}

/* 读回的一层交给帧循环：d12v_dec_read 的紧凑排列里亮度在起点、rows0 行，色度紧接其后（d12v_dec_uv），两个
 * 平面的行字节数应相同（NV12 与 P010 的色度平面是 U、V 交错，宽度与亮度同字节数）；不同时返回 0 并写两个值。
 * Width、Height 是纹理尺寸，帧循环再按这一帧的裁剪矩形取可见区。 */
static int
d12v_pure_vconf_frame(const uint8_t *buf, UINT rows0, UINT64 row_bytes0, UINT64 row_bytes1, UINT tex_width,
                      UINT tex_height, uint32_t format, VDC_FRAME *frame, char *why, size_t cap)
{
   if (row_bytes0 != row_bytes1) {
      snprintf(why, cap, "the readback rows of the two planes differ: luma %llu bytes, chroma %llu bytes",
               (unsigned long long)row_bytes0, (unsigned long long)row_bytes1);
      return 0;
   }
   frame->Luma = buf;
   frame->Chroma = buf + (size_t)rows0 * (size_t)row_bytes0;
   frame->Stride = (uint32_t)row_bytes0;
   frame->Width = tex_width;
   frame->Height = tex_height;
   frame->Layout = format == VCR_FMT_P010 ? VDC_LAYOUT_P010 : VDC_LAYOUT_NV12;
   return 1;
}

/* used[0..n) 之外的最小层号；层都被占用时返回 -1。H.264 按 DPB 里的参考表面选输出层：
 * 新的一帧不能写进还在作参考的层（VP9 的 Vpp9FrameBuild 用同一做法选表面）。 */
static int
d12v_pure_free_layer(const uint32_t *used, unsigned n, unsigned layers)
{
   for (unsigned l = 0; l < layers; l++) {
      unsigned i = 0;

      while (i < n && used[i] != l)
         i++;
      if (i == n)
         return (int)l;
   }
   return -1;
}

/* CRC32（多项式 0xEDB88320，按字节反射），与向量头的 CRC32 同一算法。crc 是运行值：
 * 起始 0xFFFFFFFF，全部数据算完后再与 0xFFFFFFFF 异或。 */
static uint32_t
d12v_pure_crc32_update(uint32_t crc, const uint8_t *p, size_t n)
{
   for (size_t i = 0; i < n; i++) {
      crc ^= p[i];
      for (unsigned b = 0; b < 8; b++)
         crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
   }
   return crc;
}

/* 向量的口径：先 Y 平面 rows 行、再 UV 平面 rows/2 行，每行 row_bytes 字节（8 位 1 字节一样本、
 * 10 位按 P010 的 16 位小端 2 字节），行距分别是 y_pitch、uv_pitch（行距为 0 时每行取同一段）。 */
static uint32_t
d12v_pure_crc_nv(const uint8_t *y, size_t y_pitch, const uint8_t *uv, size_t uv_pitch, size_t row_bytes,
                 uint32_t rows)
{
   uint32_t crc = 0xFFFFFFFFu;

   for (uint32_t r = 0; r < rows; r++)
      crc = d12v_pure_crc32_update(crc, y + (size_t)r * y_pitch, row_bytes);
   for (uint32_t r = 0; r < rows / 2u; r++)
      crc = d12v_pure_crc32_update(crc, uv + (size_t)r * uv_pitch, row_bytes);
   return crc ^ 0xFFFFFFFFu;
}

/* AV1 的 MD5 口径（libaom 的 .md5，向量头写明）：Y、U、V 三个平面的可见区依次算；8 位每样本
 * 1 字节；10 位取 P010 样本右移 6 位成 10 位样值，再按 16 位小端 2 字节算。一个分量：rows 行、
 * 每行 samples 个样本，样本间隔 step 字节，从行首偏 offset 字节起。 */
static void
d12v_pure_md5_plane(VPA_MD5 *m, const uint8_t *base, size_t pitch, uint32_t rows, uint32_t samples, int ten,
                    uint32_t step, uint32_t offset)
{
   for (uint32_t r = 0; r < rows; r++) {
      const uint8_t *p = base + (size_t)r * pitch + offset;

      for (uint32_t s = 0; s < samples; s++) {
         const uint8_t *q = p + (size_t)s * step;

         if (ten) {
            const uint32_t v = (((uint32_t)q[0] | ((uint32_t)q[1] << 8)) >> 6) & 0x3FFu;
            uint8_t b[2];

            b[0] = (uint8_t)(v & 0xFFu);
            b[1] = (uint8_t)(v >> 8);
            VpaMd5Update(m, b, 2u);
         } else {
            VpaMd5Update(m, q, 1u);
         }
      }
   }
}

/* 两平面输出（NV12 或 P010）的可见区 w×h 按 AV1 的口径算 MD5，写 32 位小写十六进制 */
static void
d12v_pure_av1_md5(const uint8_t *y, size_t y_pitch, const uint8_t *uv, size_t uv_pitch, uint32_t w, uint32_t h,
                  int ten, char hex[VPA_MD5_HEX_BYTES])
{
   const uint32_t bps = ten ? 2u : 1u;
   VPA_MD5 m;
   uint8_t digest[VPA_MD5_DIGEST_BYTES];

   VpaMd5Init(&m);
   d12v_pure_md5_plane(&m, y, y_pitch, h, w, ten, bps, 0u);
   d12v_pure_md5_plane(&m, uv, uv_pitch, (h + 1u) / 2u, (w + 1u) / 2u, ten, 2u * bps, 0u);
   d12v_pure_md5_plane(&m, uv, uv_pitch, (h + 1u) / 2u, (w + 1u) / 2u, ten, 2u * bps, bps);
   VpaMd5Final(&m, digest);
   VpaMd5Hex(digest, hex);
}

/* H.264 向量：解码顺序第 index 帧的期望 CRC32（向量头的 Frames 按显示顺序排）。找到返回 1。 */
static int
d12v_pure_h264_vector_crc(const VDV_SEGMENT *seg, uint32_t index, uint32_t *crc)
{
   for (uint32_t i = 0; i < seg->FrameCount; i++)
      if (seg->Frames[i].DecodeIndex == index) {
         *crc = seg->Frames[i].Crc32;
         return 1;
      }
   return 0;
}

/* ---- -venc：宿主写的参数集 -----------------------------------------------------
 * D3D12 编码由宿主写参数集：放在码流缓冲开头，补零到 CompressedBitstreamBufferAccessAlignment
 * 的倍数，长度作 FrameStartOffset，驱动从那里写片 NAL。字段的取值照 D3D12 视频编码规范第 6.0.0、
 * 6.0.1 节的期望值表（DirectX-Specs d3d\D3D12_Video_Encoding_H264_HEVC.md），写法照 mesa d3d12 驱动的
 * d3d12_video_encoder_nalu_writer_h264.cpp 与 _hevc.cpp（先写 RBSP 与 rbsp_trailing_bits，再加起始码
 * 00 00 00 01 与 NAL 头，按 7.4.1 插防竞争字节 0x03）。不写 AUD、SEI 与 VUI。
 * 与期望值表不同的一处：H.264 的裁剪写在下边（frame_cropping_rect_bottom_offset），表里写的是上边；
 * 编码器把图像放在编码宽高的左上角，裁上边会丢掉图像的头几行（H.264 7.4.2.1.1 的裁剪矩形）。 */

#define D12V_RBSP_MAX 128u /* 一个参数集 RBSP 的上限（本探针的参数集不到 40 字节） */

/* 按位写 RBSP 的缓冲 */
typedef struct D12V_BITW {
   uint8_t data[D12V_RBSP_MAX];
   size_t bits;  /* 已写的位数 */
   int overflow; /* 写满后为 1，此后的位丢弃 */
} D12V_BITW;

/* 写 n 位（n ≤ 32，高位先写） */
static void
d12v_bw_put(D12V_BITW *w, unsigned n, uint32_t v)
{
   for (unsigned i = n; i-- > 0;) {
      const size_t byte = w->bits >> 3;

      if (byte >= sizeof(w->data)) {
         w->overflow = 1;
         return;
      }
      if ((w->bits & 7u) == 0u)
         w->data[byte] = 0;
      if ((v >> i) & 1u)
         w->data[byte] |= (uint8_t)(0x80u >> (w->bits & 7u));
      w->bits++;
   }
}

/* ue(v)：9.1 的指数哥伦布码（v < 2^31） */
static void
d12v_bw_ue(D12V_BITW *w, uint32_t v)
{
   const uint32_t x = v + 1u;
   unsigned len = 0;

   for (uint32_t t = x; t > 1u; t >>= 1)
      len++;
   d12v_bw_put(w, len, 0u);
   d12v_bw_put(w, len + 1u, x);
}

/* se(v)：k > 0 写 2k-1，k ≤ 0 写 -2k（9.1.1） */
static void
d12v_bw_se(D12V_BITW *w, int32_t k)
{
   d12v_bw_ue(w, k > 0 ? (uint32_t)(2 * k - 1) : (uint32_t)(-2 * k));
}

/* rbsp_trailing_bits()：一个 1 再补 0 到字节边界 */
static void
d12v_bw_trailing(D12V_BITW *w)
{
   d12v_bw_put(w, 1u, 1u);
   while ((w->bits & 7u) != 0u)
      d12v_bw_put(w, 1u, 0u);
}

/* 把 RBSP 包成一个 NAL 接在 out[*pos] 之后：起始码 00 00 00 01、hdr_bytes 字节的 NAL 头、插过防竞争
 * 字节的 RBSP。返回 1 = 写成；0 = RBSP 写满或 out 放不下。 */
static int
d12v_pure_nal(uint8_t *out, size_t cap, size_t *pos, const uint8_t *hdr, unsigned hdr_bytes, const D12V_BITW *w)
{
   static const uint8_t sc[4] = { 0, 0, 0, 1 };
   const size_t n = w->bits / 8u;
   unsigned zeros = 0;

   if (w->overflow || (w->bits & 7u) != 0u || *pos + 4u + hdr_bytes > cap)
      return 0;
   memcpy(out + *pos, sc, 4u);
   memcpy(out + *pos + 4u, hdr, hdr_bytes);
   *pos += 4u + hdr_bytes;
   for (size_t i = 0; i < n; i++) {
      if (zeros >= 2u && w->data[i] <= 3u) {
         if (*pos >= cap)
            return 0;
         out[(*pos)++] = 3u;
         zeros = 0;
      }
      if (*pos >= cap)
         return 0;
      out[(*pos)++] = w->data[i];
      zeros = w->data[i] == 0u ? zeros + 1u : 0u;
   }
   return 1;
}

/* H.264 参数集的输入（取自编码配置；字段名与 D3D12 的结构对应） */
typedef struct D12V_H264_HDR {
   unsigned profile_idc;   /* 77 = Main，100 = High */
   unsigned level_idc;     /* 期望值表 6.0.0 的 level_idc */
   unsigned sps_id, pps_id;
   unsigned width, height; /* PictureTargetResolution */
   unsigned log2_max_frame_num_minus4, poc_type, log2_max_poc_lsb_minus4; /* GOP 结构 */
   unsigned max_num_ref_frames; /* 编码会话用到的最多参考帧数 */
   unsigned cabac, constrained_intra, transform_8x8; /* 编码配置的三个标志 */
   unsigned l0_refs;       /* List0ReferenceFramesCount */
} D12V_H264_HDR;

/* 写 H.264 的 SPS 与 PPS（7.3.2.1.1、7.3.2.2）。成功返回写出的字节数，失败返回 0。 */
static size_t
d12v_pure_h264_headers(const D12V_H264_HDR *h, uint8_t *out, size_t cap)
{
   static const uint8_t sps_hdr[1] = { 0x67 }; /* nal_ref_idc 3，nal_unit_type 7 */
   static const uint8_t pps_hdr[1] = { 0x68 }; /* nal_ref_idc 3，nal_unit_type 8 */
   const int high = h->profile_idc == 100u || h->profile_idc == 110u;
   const unsigned mbs_w = (h->width + 15u) / 16u, mbs_h = (h->height + 15u) / 16u;
   const unsigned crop_r = (mbs_w * 16u - h->width) / 2u, crop_b = (mbs_h * 16u - h->height) / 2u;
   D12V_BITW w;
   size_t pos = 0;

   memset(&w, 0, sizeof(w));
   d12v_bw_put(&w, 8u, h->profile_idc);
   d12v_bw_put(&w, 6u, 0u); /* constraint_set0～5_flag */
   d12v_bw_put(&w, 2u, 0u); /* reserved_zero_2bits */
   d12v_bw_put(&w, 8u, h->level_idc);
   d12v_bw_ue(&w, h->sps_id);
   if (high) {
      d12v_bw_ue(&w, 1u);    /* chroma_format_idc */
      d12v_bw_ue(&w, 0u);    /* bit_depth_luma_minus8 */
      d12v_bw_ue(&w, 0u);    /* bit_depth_chroma_minus8 */
      d12v_bw_put(&w, 1u, 0u); /* qpprime_y_zero_transform_bypass_flag */
      d12v_bw_put(&w, 1u, 0u); /* seq_scaling_matrix_present_flag */
   }
   d12v_bw_ue(&w, h->log2_max_frame_num_minus4);
   d12v_bw_ue(&w, h->poc_type);
   if (h->poc_type == 0u)
      d12v_bw_ue(&w, h->log2_max_poc_lsb_minus4);
   d12v_bw_ue(&w, h->max_num_ref_frames);
   d12v_bw_put(&w, 1u, 0u); /* gaps_in_frame_num_value_allowed_flag */
   d12v_bw_ue(&w, mbs_w - 1u);
   d12v_bw_ue(&w, mbs_h - 1u);
   d12v_bw_put(&w, 1u, 1u); /* frame_mbs_only_flag */
   d12v_bw_put(&w, 1u, 1u); /* direct_8x8_inference_flag */
   d12v_bw_put(&w, 1u, (crop_r | crop_b) != 0u);
   if ((crop_r | crop_b) != 0u) {
      d12v_bw_ue(&w, 0u);
      d12v_bw_ue(&w, crop_r);
      d12v_bw_ue(&w, 0u);
      d12v_bw_ue(&w, crop_b);
   }
   d12v_bw_put(&w, 1u, 0u); /* vui_parameters_present_flag */
   d12v_bw_trailing(&w);
   if (!d12v_pure_nal(out, cap, &pos, sps_hdr, 1u, &w))
      return 0;

   memset(&w, 0, sizeof(w));
   d12v_bw_ue(&w, h->pps_id);
   d12v_bw_ue(&w, h->sps_id);
   d12v_bw_put(&w, 1u, h->cabac);
   d12v_bw_put(&w, 1u, 0u); /* bottom_field_pic_order_in_frame_present_flag */
   d12v_bw_ue(&w, 0u);      /* num_slice_groups_minus1 */
   d12v_bw_ue(&w, h->l0_refs > 0u ? h->l0_refs - 1u : 0u);
   d12v_bw_ue(&w, 0u);      /* num_ref_idx_l1_default_active_minus1 */
   d12v_bw_put(&w, 1u, 0u); /* weighted_pred_flag */
   d12v_bw_put(&w, 2u, 0u); /* weighted_bipred_idc */
   d12v_bw_se(&w, 0);       /* pic_init_qp_minus26 */
   d12v_bw_se(&w, 0);       /* pic_init_qs_minus26 */
   d12v_bw_se(&w, 0);       /* chroma_qp_index_offset */
   d12v_bw_put(&w, 1u, 1u); /* deblocking_filter_control_present_flag */
   d12v_bw_put(&w, 1u, h->constrained_intra);
   d12v_bw_put(&w, 1u, 0u); /* redundant_pic_cnt_present_flag */
   if (high) {
      d12v_bw_put(&w, 1u, h->transform_8x8);
      d12v_bw_put(&w, 1u, 0u); /* pic_scaling_matrix_present_flag */
      d12v_bw_se(&w, 0);       /* second_chroma_qp_index_offset */
   }
   d12v_bw_trailing(&w);
   if (!d12v_pure_nal(out, cap, &pos, pps_hdr, 1u, &w))
      return 0;
   return pos;
}

/* HEVC 参数集的输入 */
typedef struct D12V_HEVC_HDR {
   unsigned profile_idc;    /* general_profile_idc：D3D12_VIDEO_ENCODER_PROFILE_HEVC 的值 + 1 */
   unsigned tier, level_idc;
   unsigned width, height;  /* PictureTargetResolution */
   unsigned block;          /* ENCODER_SUPPORT1 回答的 SubregionBlockPixelsSize */
   unsigned log2_min_cu, log2_max_cu, log2_min_tu, log2_max_tu; /* 协商出的编码配置 */
   unsigned depth_inter, depth_intra;
   unsigned amp, sao, constrained_intra, transform_skip, long_term; /* 编码配置的标志 */
   unsigned loop_filter_across_slices; /* 没有置 DISABLE_LOOP_FILTER_ACROSS_SLICES 时为 1 */
   unsigned log2_max_poc_lsb_minus4;
   unsigned max_refs;       /* MaxReferenceFramesInDPB */
   unsigned l0_refs, l1_refs;
} D12V_HEVC_HDR;

/* 编码宽高：按 SubregionBlockPixelsSize 向上对齐（期望值表 6.0.1 的 pic_width_in_luma_samples） */
static unsigned
d12v_pure_hevc_coded(unsigned v, unsigned block)
{
   return block != 0u ? (v + block - 1u) / block * block : v;
}

/* profile_tier_level(1, 0)（7.3.3） */
static void
d12v_bw_hevc_ptl(D12V_BITW *w, const D12V_HEVC_HDR *h)
{
   d12v_bw_put(w, 2u, 0u); /* general_profile_space */
   d12v_bw_put(w, 1u, h->tier);
   d12v_bw_put(w, 5u, h->profile_idc);
   for (unsigned j = 0; j < 32u; j++)
      d12v_bw_put(w, 1u, j == h->profile_idc); /* general_profile_compatibility_flag[general_profile_idc] = 1 */
   d12v_bw_put(w, 1u, 1u);  /* general_progressive_source_flag */
   d12v_bw_put(w, 1u, 0u);  /* general_interlaced_source_flag */
   d12v_bw_put(w, 1u, 1u);  /* general_non_packed_constraint_flag */
   d12v_bw_put(w, 1u, 1u);  /* general_frame_only_constraint_flag */
   d12v_bw_put(w, 32u, 0u); /* 43 位保留与约束位，再 1 位 general_inbld_flag：共 44 位 0 */
   d12v_bw_put(w, 12u, 0u);
   d12v_bw_put(w, 8u, h->level_idc);
}

/* 写 HEVC 的 VPS、SPS 与 PPS（7.3.2.1～7.3.2.3）。成功返回写出的字节数，失败返回 0。 */
static size_t
d12v_pure_hevc_headers(const D12V_HEVC_HDR *h, uint8_t *out, size_t cap)
{
   static const uint8_t vps_hdr[2] = { 32u << 1, 1u }; /* nal_unit_type 32，层 0，TemporalId 0 */
   static const uint8_t sps_hdr[2] = { 33u << 1, 1u };
   static const uint8_t pps_hdr[2] = { 34u << 1, 1u };
   const unsigned cw = d12v_pure_hevc_coded(h->width, h->block), ch = d12v_pure_hevc_coded(h->height, h->block);
   const unsigned conf = cw != h->width || ch != h->height;
   D12V_BITW w;
   size_t pos = 0;

   memset(&w, 0, sizeof(w));
   d12v_bw_put(&w, 4u, 0u);       /* vps_video_parameter_set_id */
   d12v_bw_put(&w, 2u, 3u);       /* vps_base_layer_internal_flag、vps_base_layer_available_flag */
   d12v_bw_put(&w, 6u, 0u);       /* vps_max_layers_minus1 */
   d12v_bw_put(&w, 3u, 0u);       /* vps_max_sub_layers_minus1 */
   d12v_bw_put(&w, 1u, 1u);       /* vps_temporal_id_nesting_flag */
   d12v_bw_put(&w, 16u, 0xFFFFu); /* vps_reserved_0xffff_16bits */
   d12v_bw_hevc_ptl(&w, h);
   d12v_bw_put(&w, 1u, 0u);       /* vps_sub_layer_ordering_info_present_flag */
   d12v_bw_ue(&w, h->max_refs);   /* vps_max_dec_pic_buffering_minus1 = 参考帧数 + 当前帧 - 1 */
   d12v_bw_ue(&w, 0u);            /* vps_max_num_reorder_pics：没有 B 帧 */
   d12v_bw_ue(&w, 1u);            /* vps_max_latency_increase_plus1 */
   d12v_bw_put(&w, 6u, 0u);       /* vps_max_layer_id */
   d12v_bw_ue(&w, 0u);            /* vps_num_layer_sets_minus1 */
   d12v_bw_put(&w, 1u, 0u);       /* vps_timing_info_present_flag */
   d12v_bw_put(&w, 1u, 0u);       /* vps_extension_flag */
   d12v_bw_trailing(&w);
   if (!d12v_pure_nal(out, cap, &pos, vps_hdr, 2u, &w))
      return 0;

   memset(&w, 0, sizeof(w));
   d12v_bw_put(&w, 4u, 0u); /* sps_video_parameter_set_id */
   d12v_bw_put(&w, 3u, 0u); /* sps_max_sub_layers_minus1 */
   d12v_bw_put(&w, 1u, 1u); /* sps_temporal_id_nesting_flag */
   d12v_bw_hevc_ptl(&w, h);
   d12v_bw_ue(&w, 0u);      /* sps_seq_parameter_set_id */
   d12v_bw_ue(&w, 1u);      /* chroma_format_idc */
   d12v_bw_ue(&w, cw);
   d12v_bw_ue(&w, ch);
   d12v_bw_put(&w, 1u, conf);
   if (conf) {
      d12v_bw_ue(&w, 0u);
      d12v_bw_ue(&w, (cw - h->width) >> 1);
      d12v_bw_ue(&w, 0u);
      d12v_bw_ue(&w, (ch - h->height) >> 1);
   }
   d12v_bw_ue(&w, 0u); /* bit_depth_luma_minus8 */
   d12v_bw_ue(&w, 0u); /* bit_depth_chroma_minus8 */
   d12v_bw_ue(&w, h->log2_max_poc_lsb_minus4);
   d12v_bw_put(&w, 1u, 0u); /* sps_sub_layer_ordering_info_present_flag */
   d12v_bw_ue(&w, h->max_refs);
   d12v_bw_ue(&w, 0u);
   d12v_bw_ue(&w, 1u);
   d12v_bw_ue(&w, h->log2_min_cu - 3u);
   d12v_bw_ue(&w, h->log2_max_cu - h->log2_min_cu);
   d12v_bw_ue(&w, h->log2_min_tu - 2u);
   d12v_bw_ue(&w, h->log2_max_tu - h->log2_min_tu);
   d12v_bw_ue(&w, h->depth_inter);
   d12v_bw_ue(&w, h->depth_intra);
   d12v_bw_put(&w, 1u, 0u); /* scaling_list_enabled_flag */
   d12v_bw_put(&w, 1u, h->amp);
   d12v_bw_put(&w, 1u, h->sao);
   d12v_bw_put(&w, 1u, 0u); /* pcm_enabled_flag */
   d12v_bw_ue(&w, 0u);      /* num_short_term_ref_pic_sets：参考集写在片头 */
   d12v_bw_put(&w, 1u, h->long_term);
   if (h->long_term)
      d12v_bw_ue(&w, 0u);   /* num_long_term_ref_pics_sps */
   d12v_bw_put(&w, 1u, 0u); /* sps_temporal_mvp_enabled_flag */
   d12v_bw_put(&w, 1u, 0u); /* strong_intra_smoothing_enabled_flag */
   d12v_bw_put(&w, 1u, 0u); /* vui_parameters_present_flag */
   d12v_bw_put(&w, 1u, 0u); /* sps_extension_present_flag */
   d12v_bw_trailing(&w);
   if (!d12v_pure_nal(out, cap, &pos, sps_hdr, 2u, &w))
      return 0;

   memset(&w, 0, sizeof(w));
   d12v_bw_ue(&w, 0u);      /* pps_pic_parameter_set_id */
   d12v_bw_ue(&w, 0u);      /* pps_seq_parameter_set_id */
   d12v_bw_put(&w, 1u, 0u); /* dependent_slice_segments_enabled_flag */
   d12v_bw_put(&w, 1u, 0u); /* output_flag_present_flag */
   d12v_bw_put(&w, 3u, 0u); /* num_extra_slice_header_bits */
   d12v_bw_put(&w, 1u, 0u); /* sign_data_hiding_enabled_flag */
   d12v_bw_put(&w, 1u, 1u); /* cabac_init_present_flag */
   d12v_bw_ue(&w, h->l0_refs > 0u ? h->l0_refs - 1u : 0u);
   d12v_bw_ue(&w, h->l1_refs > 0u ? h->l1_refs - 1u : 0u);
   d12v_bw_se(&w, 0);       /* init_qp_minus26 */
   d12v_bw_put(&w, 1u, h->constrained_intra);
   d12v_bw_put(&w, 1u, h->transform_skip);
   d12v_bw_put(&w, 1u, 1u); /* cu_qp_delta_enabled_flag */
   d12v_bw_ue(&w, 0u);      /* diff_cu_qp_delta_depth */
   d12v_bw_se(&w, 0);       /* pps_cb_qp_offset */
   d12v_bw_se(&w, 0);       /* pps_cr_qp_offset */
   d12v_bw_put(&w, 1u, 1u); /* pps_slice_chroma_qp_offsets_present_flag */
   d12v_bw_put(&w, 1u, 0u); /* weighted_pred_flag */
   d12v_bw_put(&w, 1u, 0u); /* weighted_bipred_flag */
   d12v_bw_put(&w, 1u, 0u); /* transquant_bypass_enabled_flag */
   d12v_bw_put(&w, 1u, 0u); /* tiles_enabled_flag */
   d12v_bw_put(&w, 1u, 0u); /* entropy_coding_sync_enabled_flag */
   d12v_bw_put(&w, 1u, h->loop_filter_across_slices);
   d12v_bw_put(&w, 1u, 1u); /* deblocking_filter_control_present_flag */
   d12v_bw_put(&w, 1u, 0u); /* deblocking_filter_override_enabled_flag */
   d12v_bw_put(&w, 1u, 0u); /* pps_deblocking_filter_disabled_flag */
   d12v_bw_se(&w, 0);       /* pps_beta_offset_div2 */
   d12v_bw_se(&w, 0);       /* pps_tc_offset_div2 */
   d12v_bw_put(&w, 1u, 0u); /* pps_scaling_list_data_present_flag */
   d12v_bw_put(&w, 1u, h->long_term); /* lists_modification_present_flag：照 mesa，开长期参考时为 1 */
   d12v_bw_ue(&w, 0u);      /* log2_parallel_merge_level_minus2 */
   d12v_bw_put(&w, 1u, 0u); /* slice_segment_header_extension_present_flag */
   d12v_bw_put(&w, 1u, 0u); /* pps_extension_present_flag */
   d12v_bw_trailing(&w);
   if (!d12v_pure_nal(out, cap, &pos, pps_hdr, 2u, &w))
      return 0;
   return pos;
}

/* ---- -venc：帧计划、PSNR 下限与码率窗 ------------------------------------------- */

/* H.264 的一帧：frame_num（按 MaxFrameNum 取模，写进片头的值）、POC（不取模的完整值）、是否作
 * 参考、参考的帧号（第 0 帧为 -1）。 */
typedef struct D12V_H264_PLAN {
   unsigned frame_num;
   unsigned poc;
   int ref;       /* 作参考 */
   int ref_frame; /* 参考的帧号 */
} D12V_H264_PLAN;

/* IDR 后全 P、每帧参考上一个作参考的帧；nonref 是不作参考的帧号（-1 表示没有）。
 * frame_num：非 IDR 帧是"上一个作参考的帧的 frame_num 加 1"（H.264 7.4.3）。
 * POC：POC 类型 2 时 tempPicOrderCnt = 2 ×（FrameNumOffset + frame_num），不作参考的帧再减 1
 * （8.2.1.3）；POC 类型 0 的帧也按这个值给（显示顺序与解码顺序相同，相邻参考帧差 2）。 */
static void
d12v_pure_h264_plan(unsigned frames, int nonref, unsigned log2_max_frame_num_minus4, D12V_H264_PLAN *out)
{
   const unsigned max_fn = 1u << (log2_max_frame_num_minus4 + 4u);
   unsigned prev_ref_fn = 0; /* 不取模 */
   int last_ref = -1;

   for (unsigned i = 0; i < frames; i++) {
      const int nr = (int)i == nonref;
      const unsigned fn = i == 0u ? 0u : prev_ref_fn + 1u;

      out[i].frame_num = fn % max_fn;
      out[i].poc = 2u * fn - (nr ? 1u : 0u);
      out[i].ref = !nr;
      out[i].ref_frame = last_ref;
      if (!nr) {
         prev_ref_fn = fn;
         last_ref = (int)i;
      }
   }
}

/* PSNR 下限（dB）：按所编的源图样取（vencprobe_core.h 的 VpcPsnrFloor）。图样 A 与 C 按 QP 分三档：
 * 30 及以下 33、31～40 为 26、41～51 为 18；图样 B 按量化噪声算，QP 越小下限越高（QP 26 为 32.67、
 * QP 30 为 28.65）。 */
static double
d12v_pure_psnr_floor(unsigned pattern, unsigned qp)
{
   return VpcPsnrFloor(pattern, qp);
}

/* CBR 的一帧按元数据的 AverageQP 取下限，所编的源图样同上。显卡不报平均 QP（AverageQP 为 0）时取
 * 31～40 一档的边界（QP 40 的下限）：图样 A 为 26 dB，图样 B 为 18.62 dB。 */
static double
d12v_pure_avgqp_floor(unsigned pattern, UINT64 avg_qp)
{
   const unsigned qp = avg_qp == 0u ? 40u : avg_qp > 51u ? 51u : (unsigned)avg_qp;

   return VpcPsnrFloor(pattern, qp);
}

/* CBR 的码率窗：frames 帧共 bytes 字节，帧率 fps_num/fps_den，目标 target 位/秒。实际码率与目标之差
 * 不超过 ±10% 时返回 1。*actual 写实际码率（位/秒），*err 写误差（百分数）。整数比较：
 * |bytes × 8 − target × frames × fps_den / fps_num| × 10 ≤ target × frames × fps_den / fps_num。 */
static int
d12v_pure_cbr_window(UINT64 bytes, unsigned frames, unsigned fps_num, unsigned fps_den, UINT64 target, double *actual,
                     double *err)
{
   const UINT64 got = bytes * 8u;
   const UINT64 want = target * frames * fps_den / (fps_num != 0u ? fps_num : 1u);
   const UINT64 diff = got > want ? got - want : want - got;

   *actual = frames != 0u ? (double)got * fps_num / ((double)frames * fps_den) : 0.0;
   *err = want != 0u ? ((double)got - (double)want) * 100.0 / (double)want : 0.0;
   return want != 0u && diff * 10u <= want;
}

/* ---- -vproc：视频处理的输入图样与 CPU 参照 ---------------------------------------
 * 配置、图样与参照的口径照解码探针的 -d3d11vp、-d3d11e2e（vdecprobe_vp.h 的 GPU 部分 VppCfg、
 * VppFillBuffer、VppThroughYuv、VppExpect、VppGot、VpE2eDeint）：那一部分依赖 D3D11，不能包含，
 * 这里按 D3D12 的读写布局重写，块色、颜色矩阵、块中心、坐标逆变换与滤镜调 vdecprobe_vp.h 纯逻辑段
 * 的同一组函数。图样与读回都按"紧凑排列"：各平面依次排列、行间无填充（d3d12probe_video.h 的
 * d12v_tex_upload、d12v_tex_readback 用的布局）；NV12、P010 的色度平面每行字节数与亮度平面相同。 */

#define D12V_VP_STREAMS 2u /* 一个配置最多几路输入 */

/* 一路输入的矩形与图样。shift 把块色序整体错开（VprBlockRgb），多路叠在一起时看得出像素来自哪一路。 */
typedef struct D12V_VP_STREAM {
   int use_src; /* 0 = 源矩形取整幅输入 */
   RECT src;
   int use_dst; /* 0 = 目标矩形取整幅输出 */
   RECT dst;
   uint32_t shift;
} D12V_VP_STREAM;

/* 一个配置。旋转、镜像、平面 alpha 与滤镜只作用在第 0 路；有这几项的配置都只有一路。 */
typedef struct D12V_VP_CFG {
   const char *name;
   DXGI_FORMAT in_fmt, out_fmt;
   UINT iw, ih, ow, oh;
   int matrix, full;   /* 输入是 YCbCr 时的矩阵与范围（VPR_*）；输出是 NV12 时固定取 BT.601 有限范围 */
   uint32_t rot;       /* 顺时针旋转：0、1 = 90°、2 = 180°、3 = 270°（VprMapBackRect 的编号） */
   int flip_h, flip_v; /* 水平、垂直镜像 */
   UINT streams;
   D12V_VP_STREAM s[D12V_VP_STREAMS];
   int use_bg;         /* 背景色（RGB 8 位）；各路目标矩形之外按它判 */
   uint8_t bg[3];
   int use_alpha;      /* 第 0 路启用平面 alpha */
   float alpha;
   int check_alpha;    /* BGRA 输出另判 A 通道等于 want_alpha */
   uint8_t want_alpha;
   int use_bright, bright_level;     /* 亮度滤镜与它的整型级别 */
   int use_contrast, contrast_level; /* 对比度滤镜与它的整型级别 */
} D12V_VP_CFG;

static int
d12v_pure_vp_is_yuv(DXGI_FORMAT f)
{
   return f == DXGI_FORMAT_NV12 || f == DXGI_FORMAT_P010 || f == DXGI_FORMAT_YUY2 || f == DXGI_FORMAT_AYUV;
}

/* 紧凑排列里一行的字节数 */
static UINT
d12v_pure_vp_row_bytes(DXGI_FORMAT f, UINT w)
{
   switch (f) {
   case DXGI_FORMAT_P010:
   case DXGI_FORMAT_YUY2:
      return w * 2u;
   case DXGI_FORMAT_AYUV:
   case DXGI_FORMAT_B8G8R8A8_UNORM:
      return w * 4u;
   default:
      return w; /* NV12 */
   }
}

/* 紧凑排列的总字节数 */
static size_t
d12v_pure_vp_bytes(DXGI_FORMAT f, UINT w, UINT h)
{
   const int planar = f == DXGI_FORMAT_NV12 || f == DXGI_FORMAT_P010;

   return (size_t)d12v_pure_vp_row_bytes(f, w) * (h + (planar ? h / 2u : 0u));
}

/* 一路输入、无旋转镜像与滤镜的配置（VppCfg） */
static void
d12v_pure_vp_cfg(D12V_VP_CFG *c, const char *name, DXGI_FORMAT in, DXGI_FORMAT out, UINT iw, UINT ih, UINT ow, UINT oh,
                 int matrix, int full)
{
   memset(c, 0, sizeof(*c));
   c->name = name;
   c->in_fmt = in;
   c->out_fmt = out;
   c->iw = iw;
   c->ih = ih;
   c->ow = ow;
   c->oh = oh;
   c->matrix = matrix;
   c->full = full;
   c->streams = 1u;
}

/* 按图样排一路输入（紧凑排列，buf 至少 d12v_pure_vp_bytes 字节，调用方先清零）。色度取 2×2 组左上
 * 样本的颜色（块是平坦的，组内四个样本同色）；YUY2 的一对像素共用的色度取两者的平均。 */
static void
d12v_pure_vp_fill(const D12V_VP_CFG *c, uint32_t shift, uint8_t *buf)
{
   const UINT w = c->iw, h = c->ih;
   const UINT pitch = d12v_pure_vp_row_bytes(c->in_fmt, w);

   for (UINT y = 0; y < h; y++) {
      uint8_t *row = buf + (size_t)y * pitch;

      for (UINT x = 0; x < w; x++) {
         uint32_t r, g, b;

         VprBlockRgb(x, y, w, h, shift, &r, &g, &b);
         switch (c->in_fmt) {
         case DXGI_FORMAT_NV12: {
            uint8_t yv, cb, cr;
            uint8_t *uv = buf + (size_t)h * pitch;

            VprRgbToYuv(r, g, b, c->matrix, c->full, &yv, &cb, &cr);
            row[x] = yv;
            if ((x & 1u) == 0u && (y & 1u) == 0u) {
               uv[(size_t)(y / 2u) * pitch + x] = cb;
               uv[(size_t)(y / 2u) * pitch + x + 1u] = cr;
            }
            break;
         }
         case DXGI_FORMAT_P010: {
            uint32_t yv, cb, cr;
            uint8_t *uv = buf + (size_t)h * pitch;

            VprRgbToYuv10(r, g, b, c->matrix, c->full, &yv, &cb, &cr);
            /* 10 位样值放在 16 位的高 10 位，小端 */
            row[x * 2u] = (uint8_t)((yv << 6) & 0xffu);
            row[x * 2u + 1u] = (uint8_t)((yv << 6) >> 8);
            if ((x & 1u) == 0u && (y & 1u) == 0u) {
               uint8_t *p = uv + (size_t)(y / 2u) * pitch + (size_t)x * 2u;

               p[0] = (uint8_t)((cb << 6) & 0xffu);
               p[1] = (uint8_t)((cb << 6) >> 8);
               p[2] = (uint8_t)((cr << 6) & 0xffu);
               p[3] = (uint8_t)((cr << 6) >> 8);
            }
            break;
         }
         case DXGI_FORMAT_YUY2: {
            uint8_t y0, cb0, cr0, y1, cb1, cr1;

            if ((x & 1u) != 0u)
               break; /* 宏像素在偶数列整四字节写入 */
            VprRgbToYuv(r, g, b, c->matrix, c->full, &y0, &cb0, &cr0);
            if (x + 1u < w) {
               uint32_t r1, g1, b1;

               VprBlockRgb(x + 1u, y, w, h, shift, &r1, &g1, &b1);
               VprRgbToYuv(r1, g1, b1, c->matrix, c->full, &y1, &cb1, &cr1);
            } else {
               y1 = y0;
               cb1 = cb0;
               cr1 = cr0;
            }
            row[x * 2u + 0u] = y0;
            row[x * 2u + 1u] = (uint8_t)((cb0 + cb1 + 1u) / 2u);
            row[x * 2u + 2u] = y1;
            row[x * 2u + 3u] = (uint8_t)((cr0 + cr1 + 1u) / 2u);
            break;
         }
         case DXGI_FORMAT_AYUV: {
            uint8_t yv, cb, cr;
            uint8_t *p = row + (size_t)x * 4u;

            VprRgbToYuv(r, g, b, c->matrix, c->full, &yv, &cb, &cr);
            p[0] = cr; /* AYUV 在内存中的顺序是 V、U、Y、A */
            p[1] = cb;
            p[2] = yv;
            p[3] = 255u;
            break;
         }
         default: { /* B8G8R8A8_UNORM */
            uint8_t *p = row + (size_t)x * 4u;

            p[0] = (uint8_t)b;
            p[1] = (uint8_t)g;
            p[2] = (uint8_t)r;
            p[3] = 255u;
            break;
         }
         }
      }
   }
}

/* 8 位 RGB 按输入格式的矩阵转成 YCbCr 再转回来：处理器收到的是 YCbCr，参照带上这一次往返的舍入
 * （VppThroughYuv）。RGB 输入原样返回。 */
static void
d12v_pure_vp_through(DXGI_FORMAT in_fmt, int matrix, int full, uint32_t r, uint32_t g, uint32_t b, uint8_t e[3])
{
   if (!d12v_pure_vp_is_yuv(in_fmt)) {
      e[0] = (uint8_t)r;
      e[1] = (uint8_t)g;
      e[2] = (uint8_t)b;
   } else if (in_fmt == DXGI_FORMAT_P010) {
      uint32_t yv, cb, cr;

      VprRgbToYuv10(r, g, b, matrix, full, &yv, &cb, &cr);
      VprYuv10ToRgb(yv, cb, cr, matrix, full, &e[0], &e[1], &e[2]);
   } else {
      uint8_t yv, cb, cr;

      VprRgbToYuv(r, g, b, matrix, full, &yv, &cb, &cr);
      VprYuvToRgb(yv, cb, cr, matrix, full, &e[0], &e[1], &e[2]);
   }
}

/* 平面 alpha 的混合：多路混合在线性伽马上做（各路先转线性、按覆盖度加权、再转回），见
 * ext-src/DirectX-Specs/d3d/D3D12_Video_Processing_LUT.md。输出颜色空间是
 * DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709，驱动取到的传输特性是 gamma 2.2（不是 2.4），这里的换算与
 * 驱动的 d3d12_video_lut_blend_linear 同一算法。k 为 1 覆盖（取这一路）、k 为 0 保留（取背景）两种
 * 照旧直接短路：省掉 powf 的取整误差，k 为 1 时取这一路、k 为 0 时取背景。 */
static uint32_t
d12v_pure_vp_blend_linear(uint32_t src, uint32_t dst, float k)
{
   if (k >= 1.0f)
      return src;
   if (k <= 0.0f)
      return dst;
   {
      const float s = powf((float)src / 255.0f, 2.2f);
      const float d = powf((float)dst / 255.0f, 2.2f);
      const float m = s * k + d * (1.0f - k);
      const float r = powf(m, 1.0f / 2.2f) * 255.0f + 0.5f;

      return (uint32_t)(r < 0.0f ? 0.0f : (r > 255.0f ? 255.0f : r));
   }
}

/* 输出像素 (x,y) 的期望值（VppExpect）：RGB 输出时是 R、G、B，NV12 输出时是 Y、Cb、Cr（BT.601 有限
 * 范围）。返回 0 = 这个像素不判：不是所在那一路的块中心，或落在各路目标矩形之外而没有设背景色。
 * 从最上面一路往下找盖住这个像素的那一路；在它里面依次是减目标矩形的起点、按比例回到源矩形的坐标、
 * 镜像与旋转的逆变换、加源矩形的起点。取到块色之后依次是输入矩阵的往返、滤镜（bright、contrast 是
 * 实际系数）、平面 alpha（在线性伽马上与背景色混合，没有设背景色时背景是黑）。 */
static int
d12v_pure_vp_expect(const D12V_VP_CFG *c, float bright, float contrast, UINT x, UINT y, uint8_t e[3])
{
   uint32_t bg[3] = { 0u, 0u, 0u };
   int hit = 0;

   if (c->use_bg) {
      bg[0] = c->bg[0];
      bg[1] = c->bg[1];
      bg[2] = c->bg[2];
   }
   for (UINT s = c->streams; s > 0u && !hit; s--) {
      const D12V_VP_STREAM *st = &c->s[s - 1u];
      const LONG dl = st->use_dst ? st->dst.left : 0;
      const LONG dt = st->use_dst ? st->dst.top : 0;
      const LONG dr = st->use_dst ? st->dst.right : (LONG)c->ow;
      const LONG db = st->use_dst ? st->dst.bottom : (LONG)c->oh;
      UINT px, py, dw, dh, sw, sh, ix, iy;
      uint32_t r, g, b;

      if ((LONG)x < dl || (LONG)y < dt || (LONG)x >= dr || (LONG)y >= db)
         continue;
      px = (UINT)((LONG)x - dl);
      py = (UINT)((LONG)y - dt);
      dw = (UINT)(dr - dl);
      dh = (UINT)(db - dt);
      sw = st->use_src ? (UINT)(st->src.right - st->src.left) : c->iw;
      sh = st->use_src ? (UINT)(st->src.bottom - st->src.top) : c->ih;
      if (!VprIsBlockCenter(px, sw, dw) || !VprIsBlockCenter(py, sh, dh))
         return 0;
      ix = px * sw / dw;
      iy = py * sh / dh;
      if (s == 1u)
         VprMapBackRect(c->rot, c->flip_h, c->flip_v, ix, iy, sw, sh, &ix, &iy);
      if (st->use_src) {
         ix += (UINT)st->src.left;
         iy += (UINT)st->src.top;
      }
      VprBlockRgb(ix, iy, c->iw, c->ih, st->shift, &r, &g, &b);
      d12v_pure_vp_through(c->in_fmt, c->matrix, c->full, r, g, b, e);
      if (s == 1u) {
         for (int k = 0; k < 3; k++) {
            uint32_t v = e[k];

            if (c->use_bright || c->use_contrast)
               v = VprFilterRgb(v, bright, contrast);
            if (c->use_alpha)
               v = d12v_pure_vp_blend_linear(v, bg[k], c->alpha);
            e[k] = (uint8_t)v;
         }
      }
      hit = 1;
   }
   if (!hit) {
      /* 背景：没有图样，沿用 8 像素的格子取点 */
      if (!c->use_bg || (x % VPP_BLK) != VPP_BLK / 2u || (y % VPP_BLK) != VPP_BLK / 2u)
         return 0;
      e[0] = (uint8_t)bg[0];
      e[1] = (uint8_t)bg[1];
      e[2] = (uint8_t)bg[2];
   }
   if (c->out_fmt == DXGI_FORMAT_NV12)
      VprRgbToYuv(e[0], e[1], e[2], VPR_M601, VPR_LIMITED, &e[0], &e[1], &e[2]);
   return 1;
}

/* 从紧凑排列的输出里取像素 (x,y) 的三个分量（次序同 d12v_pure_vp_expect）与 alpha（NV12 输出回 255）。
 * 输出只有 B8G8R8A8_UNORM 与 NV12 两种；NV12 取这个像素所在 2×2 组的那一对色度。 */
static void
d12v_pure_vp_got(DXGI_FORMAT f, UINT w, UINT h, const uint8_t *buf, UINT x, UINT y, uint32_t g[3], uint32_t *a)
{
   *a = 255u;
   if (f == DXGI_FORMAT_NV12) {
      const uint8_t *uv = buf + (size_t)w * h + (size_t)(y / 2u) * w;

      g[0] = buf[(size_t)y * w + x];
      g[1] = uv[x & ~1u];
      g[2] = uv[(x & ~1u) + 1u];
   } else {
      const uint8_t *p = buf + ((size_t)y * w + x) * 4u;

      g[0] = p[2];
      g[1] = p[1];
      g[2] = p[0];
      *a = p[3];
   }
}

/* 逐通道差超过容差（VPP_TOL = 2） */
static int
d12v_pure_vp_beyond(uint32_t got, uint32_t want)
{
   return (got > want ? got - want : want - got) > VPP_TOL;
}

/* vproc_bob 的输入（VpE2eDeint）：NV12、紧凑排列，按 8 行一条带，带 b 里顶场的行（偶数行）是第 2b 号
 * 块色、底场的行（奇数行）是第 2b+1 号块色；色度按隔行 4:2:0 排：色度第 c 行属于第 c&1 场，对应亮度的
 * 带是 c/4。同一条带里同一场的各行同色，bob 在场内补行用到的行都在带里，带中心那一行的期望值与补行的
 * 算法无关。矩阵取 BT.601 有限范围。 */
static void
d12v_pure_vp_bob_fill(UINT w, UINT h, uint8_t *buf)
{
   for (UINT row = 0; row < h; row++) {
      const uint32_t idx = ((row / VPP_BLK) * 2u + (row & 1u)) % 10u;
      uint8_t yv, cb, cr;

      VprRgbToYuv(k_vpbRgb[idx][0], k_vpbRgb[idx][1], k_vpbRgb[idx][2], VPR_M601, VPR_LIMITED, &yv, &cb, &cr);
      memset(buf + (size_t)row * w, yv, w);
   }
   for (UINT row = 0; row < h / 2u; row++) {
      const uint32_t idx = ((row / (VPP_BLK / 2u)) * 2u + (row & 1u)) % 10u;
      uint8_t yv, cb, cr;

      VprRgbToYuv(k_vpbRgb[idx][0], k_vpbRgb[idx][1], k_vpbRgb[idx][2], VPR_M601, VPR_LIMITED, &yv, &cb, &cr);
      for (UINT x = 0; x < w; x += 2u) {
         buf[(size_t)(h + row) * w + x] = cb;
         buf[(size_t)(h + row) * w + x + 1u] = cr;
      }
   }
}

/* vproc_bob 第 band 条带里第 field 场（0 = 顶场）的期望 RGB */
static void
d12v_pure_vp_bob_want(uint32_t band, uint32_t field, uint8_t e[3])
{
   const uint32_t idx = (band * 2u + field) % 10u;

   d12v_pure_vp_through(DXGI_FORMAT_NV12, VPR_M601, VPR_LIMITED, k_vpbRgb[idx][0], k_vpbRgb[idx][1], k_vpbRgb[idx][2], e);
}

/* ---- -vpure 的核对项 ---------------------------------------------------------
 * 每项一个函数：按固定输入调用上面的函数，读数写进 out（一行，键=值），全部相符时返回 1，
 * 有不符时返回 0 并把第一处不符写在 out 的开头。 */

/* 附加一段到 out（截断时保留已有内容） */
static void
d12v_pure_put(char *out, size_t n, const char *fmt, ...)
{
   const size_t used = strlen(out);
   va_list ap;

   if (used + 1 >= n)
      return;
   va_start(ap, fmt);
   vsnprintf(out + used, n - used, fmt, ap);
   va_end(ap);
}

static int
d12v_vpure_own_adapter(char *out, size_t n)
{
   static const struct {
      const char *desc;
      uint32_t vendor;
      uint32_t type_bits;
      int expect;
   } cases[] = {
      { "RK3588 GPU", 0x50434b52u, ADPICK_BIT_RENDER_SUPPORTED, 1 },
      { "NVIDIA GeForce RTX 4070 SUPER", 0x10deu, ADPICK_BIT_RENDER_SUPPORTED, 0 },
      { "RK3588 GPU", 0x10deu, ADPICK_BIT_RENDER_SUPPORTED, 0 },
      { "", 0x50434b52u, ADPICK_BIT_RENDER_SUPPORTED, 0 },
      /* 开发板上的虚拟显示器：说明与厂商号同 GPU，类型位带间接显示 */
      { "RK3588 GPU", 0x50434b52u, ADPICK_BIT_RENDER_SUPPORTED | ADPICK_BIT_INDIRECT_DISPLAY, 0 },
      /* 开发板实测：GPU 适配器，说明 "RK3588 Mali-G610 GPU (WDDM render-only)"，厂商号
       * 0x50434b52，类型位 0x010b（render + display + post + ACG） */
      { "RK3588 Mali-G610 GPU (WDDM render-only)", 0x50434b52u, 0x010bu, 1 },
      /* 开发板实测：虚拟显示器的适配器，说明与厂商号同 GPU，类型位 0x0342（display +
       * indirect display + ACG + set timings，不含 render） */
      { "RK3588 Mali-G610 GPU (WDDM render-only)", 0x50434b52u, 0x0342u, 0 },
      /* driver/rk3588gpu.inf 现行的设备说明 "RK3588 GPU"。GPU 的类型位 0x030b 是驱动包 30.0.1120.4 的
       * 开发板实测值（多了 set timings），虚拟显示器的同上一条 */
      { "RK3588 GPU", 0x50434b52u, 0x030bu, 1 },
      { "RK3588 GPU", 0x50434b52u, 0x0342u, 0 },
      /* 电脑实测：NVIDIA GeForce RTX 4070 SUPER，厂商号 0x10de，类型位 0x031b */
      { "NVIDIA GeForce RTX 4070 SUPER", 0x10deu, 0x031bu, 0 },
   };
   int ok = 1;

   out[0] = '\0';
   for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
      const int got = d12v_pure_own_adapter(cases[i].desc, cases[i].vendor, 1, cases[i].type_bits);

      if (got != cases[i].expect && ok) {
         ok = 0;
         snprintf(out, n, "case%zu desc=\"%s\" ven=0x%x type=0x%x got=%d want=%d; ", i, cases[i].desc,
                  (unsigned)cases[i].vendor, (unsigned)cases[i].type_bits, got, cases[i].expect);
      }
      d12v_pure_put(out, n, "%sc%zu=%d", i ? " " : "", i, got);
   }
   return ok;
}

static int
d12v_vpure_expect(char *out, size_t n)
{
   static const struct {
      int reported;
      int expect;
      D12V_JUDGE want;
   } cases[] = {
      { 1, 1, D12V_JUDGE_PASS },  { 1, 0, D12V_JUDGE_FAIL },  { 1, D12V_EXPECT_NONE, D12V_JUDGE_CHECK },
      { 0, 1, D12V_JUDGE_FAIL },  { 0, 0, D12V_JUDGE_PASS },  { 0, D12V_EXPECT_NONE, D12V_JUDGE_SKIP },
   };
   int ok = 1;

   out[0] = '\0';
   for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
      const D12V_JUDGE got = d12v_pure_expect(cases[i].reported, cases[i].expect);
      const char *ex = cases[i].expect == 1 ? "on" : cases[i].expect == 0 ? "off" : "none";

      if (got != cases[i].want && ok) {
         ok = 0;
         snprintf(out, n, "reported=%d expect=%s got=%s want=%s; ", cases[i].reported, ex,
                  d12v_pure_judge_name(got), d12v_pure_judge_name(cases[i].want));
      }
      d12v_pure_put(out, n, "%s%d/%s=%s", i ? " " : "", cases[i].reported, ex, d12v_pure_judge_name(got));
   }
   return ok;
}

static int
d12v_vpure_luid(char *out, size_t n)
{
   static const struct {
      const char *text;
      int ok;
      uint32_t high, low;
   } cases[] = {
      { "0:146f4", 1, 0u, 0x146f4u },
      { "0x00000000:0x000146f4", 1, 0u, 0x146f4u },
      { "146f4", 0, 0u, 0u },
      { "0:", 0, 0u, 0u },
      { "0:xyz", 0, 0u, 0u },
   };
   int ok = 1;

   out[0] = '\0';
   for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
      uint32_t h = 0xdeadu, l = 0xbeefu;
      const int got = d12v_pure_parse_luid(cases[i].text, &h, &l);
      const int match = got == cases[i].ok && (!got || (h == cases[i].high && l == cases[i].low));

      if (!match && ok) {
         ok = 0;
         snprintf(out, n, "\"%s\" got=%d %x:%x want=%d %x:%x; ", cases[i].text, got, (unsigned)h, (unsigned)l,
                  cases[i].ok, (unsigned)cases[i].high, (unsigned)cases[i].low);
      }
      if (got)
         d12v_pure_put(out, n, "%s\"%s\"=%x:%x", i ? " " : "", cases[i].text, (unsigned)h, (unsigned)l);
      else
         d12v_pure_put(out, n, "%s\"%s\"=bad_argument", i ? " " : "", cases[i].text);
   }
   return ok;
}

/* 计划表与独立写出的期望逐行比：名字、格式与期望来源（开关下标或视频单元） */
static int
d12v_vpure_decode_plan(char *out, size_t n)
{
   static const struct {
      const char *profile;
      DXGI_FORMAT format;
      int expect;
   } want[] = {
      { "H264", DXGI_FORMAT_NV12, D12V_EXP_H264 },
      { "H264", DXGI_FORMAT_P010, D12V_EXP_H264 },
      { "HEVC_MAIN", DXGI_FORMAT_NV12, D12V_EXP_HEVC },
      { "HEVC_MAIN10", DXGI_FORMAT_P010, D12V_EXP_HEVC },
      { "VP9", DXGI_FORMAT_NV12, D12V_EXP_UNIT_VDPU381 },
      { "VP9_10BIT_PROFILE2", DXGI_FORMAT_P010, D12V_EXP_UNIT_VDPU381 },
      { "AV1_PROFILE0", DXGI_FORMAT_NV12, D12V_EXP_AV1 },
      { "AV1_PROFILE0", DXGI_FORMAT_P010, D12V_EXP_AV1 },
      { "MPEG2", DXGI_FORMAT_NV12, D12V_EXP_UNIT_VDPU121 },
      { "MPEG1_VLD", DXGI_FORMAT_NV12, D12V_EXP_NEVER },
      { "MPEG1_AND_MPEG2", DXGI_FORMAT_NV12, D12V_EXP_UNIT_VDPU121 },
      { "MPEG4PT2_SIMPLE", DXGI_FORMAT_NV12, D12V_EXP_UNIT_VDPU121 },
      { "MPEG4PT2_ADVSIMPLE_NOGMC", DXGI_FORMAT_NV12, D12V_EXP_UNIT_VDPU121 },
      { "VP8", DXGI_FORMAT_NV12, D12V_EXP_UNIT_VDPU121 },
      { "MJPEG_VLD_420", DXGI_FORMAT_NV12, D12V_EXP_UNIT_RKJPEGD },
      { "MJPEG_VLD_422", DXGI_FORMAT_NV12, D12V_EXP_UNIT_RKJPEGD },
      { "MJPEG_VLD_422", DXGI_FORMAT_YUY2, D12V_EXP_UNIT_RKJPEGD },
      { "MJPEG_VLD_444", DXGI_FORMAT_NV12, D12V_EXP_UNIT_RKJPEGD },
      { "JPEG_VLD_420", DXGI_FORMAT_NV12, D12V_EXP_UNIT_RKJPEGD },
      { "JPEG_VLD_422", DXGI_FORMAT_NV12, D12V_EXP_UNIT_RKJPEGD },
      { "JPEG_VLD_422", DXGI_FORMAT_YUY2, D12V_EXP_UNIT_RKJPEGD },
      { "JPEG_VLD_444", DXGI_FORMAT_NV12, D12V_EXP_UNIT_RKJPEGD },
   };
   const unsigned nwant = (unsigned)(sizeof(want) / sizeof(want[0]));
   const unsigned profiles = d12v_pure_plan_profiles();
   int ok = (D12V_DECODE_PLAN_N == nwant) && profiles == 18u;

   out[0] = '\0';
   if (!ok)
      snprintf(out, n, "pairs=%u want=%u profiles=%u want=18; ", D12V_DECODE_PLAN_N, nwant, profiles);
   for (unsigned i = 0; i < D12V_DECODE_PLAN_N && i < nwant; i++) {
      const char *name = d12v_pure_profile_name(d12v_decode_plan[i].profile);
      const char *fmt = d12v_pure_format_name(d12v_decode_plan[i].format);
      const int row_ok = name != NULL && strcmp(name, want[i].profile) == 0 &&
                         d12v_decode_plan[i].format == want[i].format && d12v_decode_plan[i].expect == want[i].expect &&
                         d12v_pure_plan_find(d12v_decode_plan[i].profile, d12v_decode_plan[i].format) == (int)i;

      if (!row_ok && ok) {
         ok = 0;
         snprintf(out, n, "row%u got=%s/%s want=%s/%s; ", i, name ? name : "?", fmt ? fmt : "?", want[i].profile,
                  d12v_pure_format_name(want[i].format));
      }
      d12v_pure_put(out, n, "%s%s/%s", i ? " " : "", name ? name : "?", fmt ? fmt : "?");
   }
   d12v_pure_put(out, n, " profiles=%u pairs=%u", profiles, D12V_DECODE_PLAN_N);
   return ok;
}

/* -vcaps 的记数：按开发板实测的回答（十八个 profile、二十一对，正好是计划的二十一行）逐对记，
 * 计划外为 0、名单为空、二十一行都记为报出；再记两对计划外的（HEVC Main 报格式号 0，即枚举里
 * "未指定"的 DXGI_FORMAT_UNKNOWN；一个不在名表里的 GUID 报 NV12），计数为 2、计划内的标记不变。 */
static int
d12v_vpure_vcaps_seen(char *out, size_t n)
{
   static const GUID unknown_profile = { 0x12345678u, 0x9abc, 0xdef0, { 1, 2, 3, 4, 5, 6, 7, 8 } };
   D12V_DECODE_SEEN seen;
   unsigned planned = 0, marked = 0;
   int ok;

   memset(&seen, 0, sizeof(seen));
   for (unsigned i = 0; i < D12V_DECODE_PLAN_N; i++)
      planned += (unsigned)d12v_pure_seen_mark(&seen, d12v_decode_plan[i].profile, d12v_decode_plan[i].format);
   for (unsigned i = 0; i < D12V_DECODE_PLAN_N; i++)
      marked += seen.reported[i] == 1 ? 1u : 0u;
   ok = planned == D12V_DECODE_PLAN_N && marked == D12V_DECODE_PLAN_N && seen.unplanned == 0 &&
        strlen(seen.unplanned_list) == 0;
   snprintf(out, n, "board21 planned=%u marked=%u unplanned=%u list_len=%zu", planned, marked, seen.unplanned,
            strlen(seen.unplanned_list));
   planned = (unsigned)d12v_pure_seen_mark(&seen, &D3D12_VIDEO_DECODE_PROFILE_HEVC_MAIN, DXGI_FORMAT_UNKNOWN);
   planned += (unsigned)d12v_pure_seen_mark(&seen, &unknown_profile, DXGI_FORMAT_NV12);
   marked = 0;
   for (unsigned i = 0; i < D12V_DECODE_PLAN_N; i++)
      marked += seen.reported[i] == 1 ? 1u : 0u;
   ok = ok && planned == 0 && seen.unplanned == 2 && marked == D12V_DECODE_PLAN_N;
   d12v_pure_put(out, n, " extra planned=%u unplanned=%u marked=%u want=0/2/%u", planned, seen.unplanned, marked,
                 D12V_DECODE_PLAN_N);
   return ok;
}

/* level 枚举 → level_idc，以及按尺寸取最小 level（帧率都是 30/1） */
static int
d12v_vpure_level(char *out, size_t n)
{
   static const struct {
      int hevc;
      unsigned e, idc;
   } idc_cases[] = { { 0, 0u, 10u }, { 0, 1u, 11u }, { 0, 16u, 52u }, { 0, 19u, 62u },
                     { 1, 0u, 30u }, { 1, 5u, 120u }, { 1, 10u, 180u }, { 1, 12u, 186u } };
   static const struct {
      int hevc;
      uint32_t w, h;
      int e;
   } size_cases[] = { { 0, 1920u, 1080u, 11 }, { 0, 4096u, 2304u, 16 }, { 1, 1920u, 1080u, 5 }, { 1, 4096u, 2304u, 10 } };
   int ok = 1;

   out[0] = '\0';
   for (size_t i = 0; i < sizeof(idc_cases) / sizeof(idc_cases[0]); i++) {
      const unsigned got = idc_cases[i].hevc ? d12v_pure_hevc_level_idc(idc_cases[i].e)
                                             : d12v_pure_h264_level_idc(idc_cases[i].e);

      if (got != idc_cases[i].idc && ok) {
         ok = 0;
         snprintf(out, n, "%s enum %u got idc %u want %u; ", idc_cases[i].hevc ? "hevc" : "h264", idc_cases[i].e, got,
                  idc_cases[i].idc);
      }
      d12v_pure_put(out, n, "%s%s:%u->%u", i ? " " : "", idc_cases[i].hevc ? "hevc" : "h264", idc_cases[i].e, got);
   }
   for (size_t i = 0; i < sizeof(size_cases) / sizeof(size_cases[0]); i++) {
      const int got = size_cases[i].hevc ? d12v_pure_hevc_min_level(size_cases[i].w, size_cases[i].h, 30u, 1u)
                                         : d12v_pure_h264_min_level(size_cases[i].w, size_cases[i].h, 30u, 1u);

      if (got != size_cases[i].e && ok) {
         ok = 0;
         snprintf(out, n, "%s %ux%u@30 got min level %d want %d; ", size_cases[i].hevc ? "hevc" : "h264",
                  (unsigned)size_cases[i].w, (unsigned)size_cases[i].h, got, size_cases[i].e);
      }
      d12v_pure_put(out, n, " %s:%ux%u@30->%d", size_cases[i].hevc ? "hevc" : "h264", (unsigned)size_cases[i].w,
                    (unsigned)size_cases[i].h, got);
   }
   return ok;
}

/* 本驱动的编码取值表的自洽：level 与分辨率的上下限、最大 level 的 level_idc（H.264 5.2、
 * HEVC 6）、SubregionBlockPixelsSize 能整除 1920、QPMapRegionPixelsSize 是 2 的幂、建议的
 * level 等于 1920×1080@30 所需的最小 level。 */
static int
d12v_vpure_encode_caps(char *out, size_t n)
{
   static const unsigned max_idc[2] = { 52u, 180u };
   int ok = 1;

   out[0] = '\0';
   for (unsigned k = 0; k < 2u; k++) {
      const D12V_ENC_OWN *o = &d12v_enc_own[k];
      const unsigned idc = k ? d12v_pure_hevc_level_idc(o->max_level) : d12v_pure_h264_level_idc(o->max_level);
      const int need = k ? d12v_pure_hevc_min_level(1920u, 1080u, 30u, 1u) : d12v_pure_h264_min_level(1920u, 1080u, 30u, 1u);
      const char *bad = NULL;

      if (o->min_level > o->max_level)
         bad = "min_level>max_level";
      else if (idc != max_idc[k])
         bad = "max_level idc";
      else if (o->min_w > o->max_w || o->min_h > o->max_h || o->max_w < 1920u || o->max_h < 1080u)
         bad = "resolution range";
      else if (o->subregion_block == 0u || 1920u % o->subregion_block != 0u)
         bad = "subregion_block does not divide 1920";
      else if (o->qpmap_block == 0u || (o->qpmap_block & (o->qpmap_block - 1u)) != 0u)
         bad = "qpmap_block not a power of 2";
      else if (need < 0 || o->suggested_level != (unsigned)need || o->suggested_level > o->max_level)
         bad = "suggested_level";
      if (bad != NULL && ok) {
         ok = 0;
         snprintf(out, n, "%s %s; ", o->codec, bad);
      }
      d12v_pure_put(out, n,
                    "%s%s level=%u..%u(max_idc=%u) res=%ux%u..%ux%u mult=%u/%u subregions=%u block=%u qpmap=%u "
                    "suggested=%u(need=%d) l0p=%u l1b=%u dpb=%u ltr=%u",
                    k ? " | " : "", o->codec, o->min_level, o->max_level, idc, o->min_w, o->min_h, o->max_w, o->max_h,
                    o->w_mult, o->h_mult, o->max_subregions, o->subregion_block, o->qpmap_block, o->suggested_level, need,
                    o->l0_p, o->l1_b, o->dpb, o->ltr);
   }
   return ok;
}

/* NV12 纹理数组 17 层、1 级 mip：层 0、5、16 的平面 0 与平面 1 的子资源号 */
static int
d12v_vpure_subresource(char *out, size_t n)
{
   static const struct {
      UINT layer, plane, want;
   } cases[] = { { 0u, 0u, 0u }, { 5u, 0u, 5u }, { 16u, 0u, 16u }, { 0u, 1u, 17u }, { 5u, 1u, 22u }, { 16u, 1u, 33u } };
   int ok = 1;

   out[0] = '\0';
   for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
      const UINT got = d12v_pure_subresource(0u, cases[i].layer, cases[i].plane, 1u, 17u);

      if (got != cases[i].want && ok) {
         ok = 0;
         snprintf(out, n, "layer %u plane %u got %u want %u; ", cases[i].layer, cases[i].plane, got, cases[i].want);
      }
      d12v_pure_put(out, n, "%sl%u/p%u=%u", i ? " " : "", cases[i].layer, cases[i].plane, got);
   }
   /* 输出纹理的宽高取整（d12v_pure_tex_size）：175×143 是开发板上 VP8 两段奇数尺寸码流的实测尺寸 */
   {
      static const struct {
         DXGI_FORMAT fmt;
         UINT w, h, tw, th;
      } tex[] = { { DXGI_FORMAT_NV12, 175u, 143u, 176u, 144u },          { DXGI_FORMAT_P010, 1u, 1u, 2u, 2u },
                  { DXGI_FORMAT_YUY2, 175u, 143u, 176u, 143u },          { DXGI_FORMAT_NV12, 1920u, 1080u, 1920u, 1080u },
                  { DXGI_FORMAT_B8G8R8A8_UNORM, 175u, 143u, 175u, 143u } };

      for (size_t i = 0; i < sizeof(tex) / sizeof(tex[0]); i++) {
         UINT tw = 0u, th = 0u;

         d12v_pure_tex_size(tex[i].fmt, tex[i].w, tex[i].h, &tw, &th);
         if ((tw != tex[i].tw || th != tex[i].th) && ok) {
            ok = 0;
            d12v_pure_put(out, n, "; tex %s %ux%u got %ux%u want %ux%u", d12v_pure_format_name(tex[i].fmt), tex[i].w,
                          tex[i].h, tw, th, tex[i].tw, tex[i].th);
         }
         d12v_pure_put(out, n, " %s:%ux%u->%ux%u", d12v_pure_format_name(tex[i].fmt), tex[i].w, tex[i].h, tw, th);
      }
   }
   return ok;
}

/* 64×64 全 0 的 NV12 与 P010 按向量的口径（Y 64 行、再 UV 32 行）算 CRC32；另核算法本身的
 * 标准校验值（"123456789" → 0xCBF43926）。期望由 Python zlib.crc32 算出。行距给 0：每行都取
 * 同一段全 0 的字节，不必分配整帧。 */
static int
d12v_vpure_crc_layout(char *out, size_t n)
{
   static const uint8_t zero[128] = { 0 };
   static const uint8_t check[9] = { '1', '2', '3', '4', '5', '6', '7', '8', '9' };
   const uint32_t nv12 = d12v_pure_crc_nv(zero, 0u, zero, 0u, 64u, 64u);
   const uint32_t p010 = d12v_pure_crc_nv(zero, 0u, zero, 0u, 128u, 64u);
   const uint32_t std = d12v_pure_crc32_update(0xFFFFFFFFu, check, sizeof(check)) ^ 0xFFFFFFFFu;
   const int ok = nv12 == 0xCAFEC33Fu && p010 == 0x8A258AECu && std == 0xCBF43926u;

   snprintf(out, n, "%snv12_64x64_zero=0x%08X(want 0xCAFEC33F) p010_64x64_zero=0x%08X(want 0x8A258AEC) "
                    "check_123456789=0x%08X(want 0xCBF43926)",
            ok ? "" : "mismatch; ", nv12, p010, std);
   return ok;
}

/* venc_nonref 的帧计划：十帧，第 5 帧不作参考，log2_max_frame_num_minus4 为 4。期望取自
 * d12v_split_ref.py 第 7 节（frame_num 0 1 2 3 4 5 5 6 7 8、POC 0 2 4 6 8 9 10 12 14 16、第 6 帧参考第 4 帧）。 */
static int
d12v_vpure_h264_plan(char *out, size_t n)
{
   static const unsigned want_fn[10] = { 0, 1, 2, 3, 4, 5, 5, 6, 7, 8 };
   static const unsigned want_poc[10] = { 0, 2, 4, 6, 8, 9, 10, 12, 14, 16 };
   static const int want_ref[10] = { -1, 0, 1, 2, 3, 4, 4, 6, 7, 8 };
   D12V_H264_PLAN p[10];
   int ok = 1;

   out[0] = '\0';
   d12v_pure_h264_plan(10u, 5, 4u, p);
   for (unsigned i = 0; i < 10u; i++) {
      const int row_ok = p[i].frame_num == want_fn[i] && p[i].poc == want_poc[i] && p[i].ref == (i != 5u) &&
                         p[i].ref_frame == want_ref[i];

      if (!row_ok && ok) {
         ok = 0;
         snprintf(out, n, "frame %u got fn=%u poc=%u ref=%d ref_frame=%d want fn=%u poc=%u ref=%d ref_frame=%d; ", i,
                  p[i].frame_num, p[i].poc, p[i].ref, p[i].ref_frame, want_fn[i], want_poc[i], i != 5u, want_ref[i]);
      }
      d12v_pure_put(out, n, "%s%u/%u%s", i ? " " : "", p[i].frame_num, p[i].poc, p[i].ref ? "" : "(nonref)");
   }
   d12v_pure_put(out, n, " frame6_ref=%d", p[6].ref_frame);
   return ok;
}

/* PSNR 下限按所编的图样取：图样 A 在 QP 26、30、31、40、41、51 → 33、33、26、26、18、18 dB，与
 * VpcPsnrFloor 按图样 A 的取值相同；图样 B 在 QP 30、31、40、41 上与 VpcPsnrFloor 按图样 B 的取值相同
 * （28.65、27.65、18.62、17.62 dB）。AverageQP 0 取 QP 40 的下限：图样 A 26 dB、图样 B 18.62 dB。 */
static int
d12v_vpure_psnr_floor(char *out, size_t n)
{
   static const unsigned qp[6] = { 26u, 30u, 31u, 40u, 41u, 51u };
   static const double want_a[6] = { 33.0, 33.0, 26.0, 26.0, 18.0, 18.0 };
   static const unsigned qp_b[4] = { 30u, 31u, 40u, 41u };
   int ok = 1;

   out[0] = '\0';
   for (unsigned i = 0; i < 6u; i++) {
      const double got = d12v_pure_psnr_floor(VPC_PATTERN_A, qp[i]);

      if (got != want_a[i]) {
         if (ok)
            snprintf(out, n, "pattern A qp %u got %.2f want %.2f; ", qp[i], got, want_a[i]);
         ok = 0;
      }
      if (got != VpcPsnrFloor(VPC_PATTERN_A, qp[i])) {
         if (ok)
            snprintf(out, n, "pattern A qp %u got %.2f, VpcPsnrFloor gives %.2f; ", qp[i], got,
                     VpcPsnrFloor(VPC_PATTERN_A, qp[i]));
         ok = 0;
      }
      d12v_pure_put(out, n, "%sA/qp%u=%.2f", i ? " " : "", qp[i], got);
   }
   for (unsigned i = 0; i < 4u; i++) {
      const double got = d12v_pure_psnr_floor(VPC_PATTERN_B, qp_b[i]);
      const double vpc = VpcPsnrFloor(VPC_PATTERN_B, qp_b[i]);

      if (got != vpc) {
         if (ok)
            snprintf(out, n, "pattern B qp %u got %.2f, VpcPsnrFloor gives %.2f; ", qp_b[i], got, vpc);
         ok = 0;
      }
      d12v_pure_put(out, n, " B/qp%u=%.2f", qp_b[i], got);
   }
   for (unsigned p = 0; p < 2u; p++) {
      const double zero = d12v_pure_avgqp_floor(p == 0u ? VPC_PATTERN_A : VPC_PATTERN_B, 0u);
      const double want = VpcPsnrFloor(p == 0u ? VPC_PATTERN_A : VPC_PATTERN_B, 40u);

      if (zero != want) {
         if (ok)
            snprintf(out, n, "average_qp 0, pattern %c got %.2f want %.2f; ", p == 0u ? 'A' : 'B', zero, want);
         ok = 0;
      }
      d12v_pure_put(out, n, " avg_qp0_%c=%.2f", p == 0u ? 'A' : 'B', zero);
   }
   return ok;
}

/* 码率窗：60 帧、30/1、目标 4 Mbit/s；1,000,000 字节 → 4.0 Mbit/s 误差 0%，1,100,000 → +10%（窗内），
 * 1,100,001 与 899,999 → 超出 ±10% */
static int
d12v_vpure_cbr_window(char *out, size_t n)
{
   static const struct {
      UINT64 bytes;
      int in;
   } cases[] = { { 1000000u, 1 }, { 1100000u, 1 }, { 1100001u, 0 }, { 899999u, 0 }, { 900000u, 1 } };
   int ok = 1;

   out[0] = '\0';
   for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
      double actual = 0.0, err = 0.0;
      const int in = d12v_pure_cbr_window(cases[i].bytes, 60u, 30u, 1u, 4000000u, &actual, &err);

      if (in != cases[i].in && ok) {
         ok = 0;
         snprintf(out, n, "bytes %llu got in=%d want in=%d; ", (unsigned long long)cases[i].bytes, in, cases[i].in);
      }
      d12v_pure_put(out, n, "%s%llu=%.6fMbps(%+.5f%%,%s)", i ? " " : "", (unsigned long long)cases[i].bytes,
                    actual / 1e6, err, in ? "in" : "out");
   }
   return ok;
}

/* 编码元数据的布局：解析后的 D3D12_VIDEO_ENCODER_OUTPUT_METADATA 72 字节（九个 UINT64），其后每个
 * 子区域一个 24 字节的 D3D12_VIDEO_ENCODER_FRAME_SUBREGION_METADATA（SDK d3d12video.h 的两个结构：前者九个 UINT64，
 * 后者三个 UINT64） */
static int
d12v_vpure_metadata(char *out, size_t n)
{
   const size_t head = sizeof(D3D12_VIDEO_ENCODER_OUTPUT_METADATA);
   const size_t sub = sizeof(D3D12_VIDEO_ENCODER_FRAME_SUBREGION_METADATA);
   const int ok = head == 72u && sub == 24u;

   snprintf(out, n, "%soutput_metadata=%zu(want 72) subregion_metadata=%zu(want 24) full_frame=%zu(want 96)",
            ok ? "" : "mismatch; ", head, sub, head + sub);
   return ok;
}

/* 参数集读回的逐字段核对：记字段数与第一处不符 */
typedef struct D12V_HDR_CK {
   unsigned fields;
   unsigned bad;
   char first[192];
} D12V_HDR_CK;

static void
d12v_hdr_ck(D12V_HDR_CK *k, const char *cfg, const char *field, int64_t got, int64_t want)
{
   k->fields++;
   if (got == want)
      return;
   if (k->bad++ == 0u)
      snprintf(k->first, sizeof(k->first), "%s %s got %lld want %lld", cfg, field, (long long)got, (long long)want);
}

/* H.264 的一组：写出、按 Annex B 切 NAL、用 vdecprobe_h264.h 的 VphParseSps 与 VphParsePps 读回，
 * 与期望值表 6.0.0 逐字段比。want_* 是按期望值表的式子手算的值。 */
typedef struct D12V_H264_HDR_WANT {
   const char *name;
   D12V_H264_HDR in;
   unsigned mbs_w, mbs_h;      /* pic_width_in_mbs_minus1 + 1、pic_height_in_map_units_minus1 + 1 */
   unsigned crop, crop_bottom; /* frame_cropping_flag、frame_cropping_rect_bottom_offset */
   unsigned width, height;     /* 裁剪后的宽高 */
} D12V_H264_HDR_WANT;

static void
d12v_vpure_h264_hdr(const D12V_H264_HDR_WANT *c, D12V_HDR_CK *k)
{
   uint8_t buf[256], rbsp[D12V_RBSP_MAX * 2u];
   const size_t bytes = d12v_pure_h264_headers(&c->in, buf, sizeof(buf));
   size_t pos = 0;
   VPH_NAL nal;
   VPH_SPS sps;
   VPH_PPS pps;
   int got_sps = 0, got_pps = 0;

   memset(&sps, 0, sizeof(sps));
   memset(&pps, 0, sizeof(pps));
   d12v_hdr_ck(k, c->name, "written_bytes>0", bytes > 0u, 1);
   while (bytes > 0u && VphNextNal(buf, bytes, &pos, &nal) != 0) {
      const unsigned type = buf[nal.Header] & 0x1Fu;
      size_t rb = 0;
      VPH_BITS b;

      if (VphUnescape(buf + nal.Payload, nal.End - nal.Payload, rbsp, sizeof(rbsp), &rb) != VPH_OK)
         break;
      VphBitsInit(&b, rbsp, rb);
      if (type == 7u)
         got_sps = VphParseSps(&b, &sps) == VPH_OK;
      else if (type == 8u && got_sps)
         got_pps = VphParsePps(&b, &sps, &pps) == VPH_OK;
   }
   d12v_hdr_ck(k, c->name, "sps_parsed", got_sps, 1);
   d12v_hdr_ck(k, c->name, "pps_parsed", got_pps, 1);
   d12v_hdr_ck(k, c->name, "profile_idc", sps.ProfileIdc, c->in.profile_idc);
   d12v_hdr_ck(k, c->name, "constraint_set_flags", sps.ConstraintFlags, 0);
   d12v_hdr_ck(k, c->name, "level_idc", sps.LevelIdc, c->in.level_idc);
   d12v_hdr_ck(k, c->name, "seq_parameter_set_id", sps.SpsId, c->in.sps_id);
   d12v_hdr_ck(k, c->name, "chroma_format_idc", sps.ChromaFormatIdc, 1);
   d12v_hdr_ck(k, c->name, "bit_depth_luma_minus8", sps.BitDepthLumaMinus8, 0);
   d12v_hdr_ck(k, c->name, "bit_depth_chroma_minus8", sps.BitDepthChromaMinus8, 0);
   d12v_hdr_ck(k, c->name, "qpprime_y_zero_transform_bypass_flag", sps.QpprimeYZeroTransformBypassFlag, 0);
   d12v_hdr_ck(k, c->name, "seq_scaling_matrix_present_flag", sps.ScalingMatrixPresent, 0);
   d12v_hdr_ck(k, c->name, "log2_max_frame_num_minus4", sps.Log2MaxFrameNumMinus4, c->in.log2_max_frame_num_minus4);
   d12v_hdr_ck(k, c->name, "pic_order_cnt_type", sps.PicOrderCntType, c->in.poc_type);
   d12v_hdr_ck(k, c->name, "log2_max_pic_order_cnt_lsb_minus4", sps.Log2MaxPicOrderCntLsbMinus4,
               c->in.poc_type == 0u ? c->in.log2_max_poc_lsb_minus4 : 0u);
   d12v_hdr_ck(k, c->name, "max_num_ref_frames", sps.MaxNumRefFrames, 1);
   d12v_hdr_ck(k, c->name, "gaps_in_frame_num_value_allowed_flag", sps.GapsInFrameNumValueAllowedFlag, 0);
   d12v_hdr_ck(k, c->name, "pic_width_in_mbs", sps.PicWidthInMbs, c->mbs_w);
   d12v_hdr_ck(k, c->name, "pic_height_in_map_units", sps.PicHeightInMapUnits, c->mbs_h);
   d12v_hdr_ck(k, c->name, "frame_mbs_only_flag", sps.FrameMbsOnlyFlag, 1);
   d12v_hdr_ck(k, c->name, "direct_8x8_inference_flag", sps.Direct8x8InferenceFlag, 1);
   d12v_hdr_ck(k, c->name, "frame_cropping_flag", sps.FrameCroppingFlag, c->crop);
   d12v_hdr_ck(k, c->name, "frame_crop_left_offset", sps.FrameCropLeftOffset, 0);
   d12v_hdr_ck(k, c->name, "frame_crop_right_offset", sps.FrameCropRightOffset, 0);
   d12v_hdr_ck(k, c->name, "frame_crop_top_offset", sps.FrameCropTopOffset, 0);
   d12v_hdr_ck(k, c->name, "frame_crop_bottom_offset", sps.FrameCropBottomOffset, c->crop_bottom);
   d12v_hdr_ck(k, c->name, "vui_parameters_present_flag", sps.VuiPresent, 0);
   d12v_hdr_ck(k, c->name, "cropped_width", sps.Width, c->width);
   d12v_hdr_ck(k, c->name, "cropped_height", sps.Height, c->height);
   d12v_hdr_ck(k, c->name, "pic_parameter_set_id", pps.PpsId, c->in.pps_id);
   d12v_hdr_ck(k, c->name, "pps.seq_parameter_set_id", pps.SpsId, c->in.sps_id);
   d12v_hdr_ck(k, c->name, "entropy_coding_mode_flag", pps.EntropyCodingModeFlag, c->in.cabac);
   d12v_hdr_ck(k, c->name, "bottom_field_pic_order_in_frame_present_flag", pps.BottomFieldPicOrderInFramePresentFlag, 0);
   d12v_hdr_ck(k, c->name, "num_slice_groups_minus1", pps.NumSliceGroupsMinus1, 0);
   d12v_hdr_ck(k, c->name, "num_ref_idx_l0_default_active_minus1", pps.NumRefIdxL0DefaultActiveMinus1, 0);
   d12v_hdr_ck(k, c->name, "num_ref_idx_l1_default_active_minus1", pps.NumRefIdxL1DefaultActiveMinus1, 0);
   d12v_hdr_ck(k, c->name, "weighted_pred_flag", pps.WeightedPredFlag, 0);
   d12v_hdr_ck(k, c->name, "weighted_bipred_idc", pps.WeightedBipredIdc, 0);
   d12v_hdr_ck(k, c->name, "pic_init_qp_minus26", pps.PicInitQpMinus26, 0);
   d12v_hdr_ck(k, c->name, "pic_init_qs_minus26", pps.PicInitQsMinus26, 0);
   d12v_hdr_ck(k, c->name, "chroma_qp_index_offset", pps.ChromaQpIndexOffset, 0);
   d12v_hdr_ck(k, c->name, "deblocking_filter_control_present_flag", pps.DeblockingFilterControlPresentFlag, 1);
   d12v_hdr_ck(k, c->name, "constrained_intra_pred_flag", pps.ConstrainedIntraPredFlag, c->in.constrained_intra);
   d12v_hdr_ck(k, c->name, "redundant_pic_cnt_present_flag", pps.RedundantPicCntPresentFlag, 0);
   d12v_hdr_ck(k, c->name, "transform_8x8_mode_flag", pps.Transform8x8ModeFlag, c->in.transform_8x8);
   d12v_hdr_ck(k, c->name, "pic_scaling_matrix_present_flag", pps.PicScalingMatrixPresentFlag, 0);
   d12v_hdr_ck(k, c->name, "second_chroma_qp_index_offset", pps.SecondChromaQpIndexOffset, 0);
}

/* HEVC 的一组：写出、用 HpheSplitAnnexB 切 NAL；VPS 用 vdecprobe_hevc.h 的位读取函数逐字段读
 * （该头不解析 VPS），SPS、PPS 用 HpheParseSpsNal 与 HpheParsePpsNal 读回，与期望值表 6.0.1 逐字段比。 */
typedef struct D12V_HEVC_HDR_WANT {
   const char *name;
   D12V_HEVC_HDR in;
   unsigned coded_w, coded_h;   /* pic_width/height_in_luma_samples */
   unsigned conf, conf_right, conf_bottom;
} D12V_HEVC_HDR_WANT;

static void
d12v_vpure_hevc_hdr(const D12V_HEVC_HDR_WANT *c, D12V_HDR_CK *k, HPHE_SPS *sps, HPHE_SPS *vps_ptl, HPHE_PPS *pps)
{
   uint8_t buf[320], rbsp[D12V_RBSP_MAX * 2u];
   const size_t bytes = d12v_pure_hevc_headers(&c->in, buf, sizeof(buf));
   HPHE_NAL nals[4];
   uint32_t count = 0;
   HPHE_ERR err;
   int split = 0, sps_ok = 0, pps_ok = 0, vps_ok = 0;
   uint32_t vps[13];

   memset(sps, 0, sizeof(*sps));
   memset(vps_ptl, 0, sizeof(*vps_ptl));
   memset(pps, 0, sizeof(*pps));
   memset(vps, 0xFF, sizeof(vps));
   d12v_hdr_ck(k, c->name, "written_bytes>0", bytes > 0u, 1);
   if (bytes > 0u)
      split = HpheSplitAnnexB(buf, bytes, nals, 4u, &count, &err) == HPHE_OK && count == 3u;
   d12v_hdr_ck(k, c->name, "nal_count_3", split, 1);
   if (split) {
      size_t rb = 0;
      HPHE_BITS r;

      d12v_hdr_ck(k, c->name, "nal_types_32_33_34", nals[0].Type * 10000u + nals[1].Type * 100u + nals[2].Type, 323334);
      if (HpheUnescape(buf + nals[0].Payload, nals[0].End - nals[0].Payload, rbsp, sizeof(rbsp), &rb, &err) == HPHE_OK) {
         HpheBitsInit(&r, rbsp, rb);
         vps[0] = HpheReadBits(&r, "vps_video_parameter_set_id", 4);
         vps[1] = HpheReadBits(&r, "vps_base_layer_flags", 2);
         vps[2] = HpheReadBits(&r, "vps_max_layers_minus1", 6);
         vps[3] = HpheReadBits(&r, "vps_max_sub_layers_minus1", 3);
         vps[4] = HpheReadBits(&r, "vps_temporal_id_nesting_flag", 1);
         vps[5] = HpheReadBits(&r, "vps_reserved_0xffff_16bits", 16);
         HpheReadProfileTierLevel(&r, 0u, vps_ptl);
         vps[6] = HpheReadBits(&r, "vps_sub_layer_ordering_info_present_flag", 1);
         vps[7] = HpheReadUe(&r, "vps_max_dec_pic_buffering_minus1");
         vps[8] = HpheReadUe(&r, "vps_max_num_reorder_pics");
         vps[9] = HpheReadUe(&r, "vps_max_latency_increase_plus1");
         vps[10] = HpheReadBits(&r, "vps_max_layer_id", 6);
         vps[11] = HpheReadUe(&r, "vps_num_layer_sets_minus1");
         vps[12] = HpheReadBits(&r, "vps_timing_info_present_flag", 1) * 2u;
         vps[12] += HpheReadBits(&r, "vps_extension_flag", 1);
         vps_ok = r.Err == HPHE_OK;
      }
      sps_ok = HpheParseSpsNal(buf + nals[1].Header, nals[1].End - nals[1].Header, rbsp, sizeof(rbsp), sps, &err) == HPHE_OK;
      pps_ok = HpheParsePpsNal(buf + nals[2].Header, nals[2].End - nals[2].Header, rbsp, sizeof(rbsp), pps, &err) == HPHE_OK;
   }
   d12v_hdr_ck(k, c->name, "vps_parsed", vps_ok, 1);
   d12v_hdr_ck(k, c->name, "sps_parsed", sps_ok, 1);
   d12v_hdr_ck(k, c->name, "pps_parsed", pps_ok, 1);
   d12v_hdr_ck(k, c->name, "vps_video_parameter_set_id", vps[0], 0);
   d12v_hdr_ck(k, c->name, "vps_base_layer_internal_and_available_flag", vps[1], 3);
   d12v_hdr_ck(k, c->name, "vps_max_layers_minus1", vps[2], 0);
   d12v_hdr_ck(k, c->name, "vps_max_sub_layers_minus1", vps[3], 0);
   d12v_hdr_ck(k, c->name, "vps_temporal_id_nesting_flag", vps[4], 1);
   d12v_hdr_ck(k, c->name, "vps_reserved_ffff_16bits", vps[5], 0xFFFF);
   d12v_hdr_ck(k, c->name, "vps.general_profile_space", vps_ptl->ProfileSpace, 0);
   d12v_hdr_ck(k, c->name, "vps.general_tier_flag", vps_ptl->TierFlag, c->in.tier);
   d12v_hdr_ck(k, c->name, "vps.general_profile_idc", vps_ptl->ProfileIdc, c->in.profile_idc);
   d12v_hdr_ck(k, c->name, "vps.general_level_idc", vps_ptl->LevelIdc, c->in.level_idc);
   d12v_hdr_ck(k, c->name, "vps_sub_layer_ordering_info_present_flag", vps[6], 0);
   d12v_hdr_ck(k, c->name, "vps_max_dec_pic_buffering_minus1", vps[7], c->in.max_refs);
   d12v_hdr_ck(k, c->name, "vps_max_num_reorder_pics", vps[8], 0);
   d12v_hdr_ck(k, c->name, "vps_max_latency_increase_plus1", vps[9], 1);
   d12v_hdr_ck(k, c->name, "vps_max_layer_id", vps[10], 0);
   d12v_hdr_ck(k, c->name, "vps_num_layer_sets_minus1", vps[11], 0);
   d12v_hdr_ck(k, c->name, "vps_timing_info_present_and_extension_flag", vps[12], 0);
   d12v_hdr_ck(k, c->name, "sps_video_parameter_set_id", sps->VpsId, 0);
   d12v_hdr_ck(k, c->name, "sps_max_sub_layers_minus1", sps->MaxSubLayersMinus1, 0);
   d12v_hdr_ck(k, c->name, "sps_temporal_id_nesting_flag", sps->TemporalIdNesting, 1);
   d12v_hdr_ck(k, c->name, "general_profile_space", sps->ProfileSpace, 0);
   d12v_hdr_ck(k, c->name, "general_tier_flag", sps->TierFlag, c->in.tier);
   d12v_hdr_ck(k, c->name, "general_profile_idc", sps->ProfileIdc, c->in.profile_idc);
   d12v_hdr_ck(k, c->name, "general_level_idc", sps->LevelIdc, c->in.level_idc);
   d12v_hdr_ck(k, c->name, "sps_seq_parameter_set_id", sps->SpsId, 0);
   d12v_hdr_ck(k, c->name, "chroma_format_idc", sps->ChromaFormatIdc, 1);
   d12v_hdr_ck(k, c->name, "pic_width_in_luma_samples", sps->Width, c->coded_w);
   d12v_hdr_ck(k, c->name, "pic_height_in_luma_samples", sps->Height, c->coded_h);
   d12v_hdr_ck(k, c->name, "conformance_window_flag", sps->ConformanceWindowFlag, c->conf);
   d12v_hdr_ck(k, c->name, "conf_win_left_offset", sps->ConfWinLeftOffset, 0);
   d12v_hdr_ck(k, c->name, "conf_win_right_offset", sps->ConfWinRightOffset, c->conf_right);
   d12v_hdr_ck(k, c->name, "conf_win_top_offset", sps->ConfWinTopOffset, 0);
   d12v_hdr_ck(k, c->name, "conf_win_bottom_offset", sps->ConfWinBottomOffset, c->conf_bottom);
   d12v_hdr_ck(k, c->name, "bit_depth_luma_minus8", sps->BitDepthLumaMinus8, 0);
   d12v_hdr_ck(k, c->name, "bit_depth_chroma_minus8", sps->BitDepthChromaMinus8, 0);
   d12v_hdr_ck(k, c->name, "log2_max_pic_order_cnt_lsb_minus4", sps->Log2MaxPocLsbMinus4, c->in.log2_max_poc_lsb_minus4);
   d12v_hdr_ck(k, c->name, "sps_sub_layer_ordering_info_present_flag", sps->SubLayerOrderingInfoPresent, 0);
   d12v_hdr_ck(k, c->name, "sps_max_dec_pic_buffering_minus1", sps->MaxDecPicBufferingMinus1, c->in.max_refs);
   d12v_hdr_ck(k, c->name, "sps_max_num_reorder_pics", sps->MaxNumReorderPics, 0);
   d12v_hdr_ck(k, c->name, "log2_min_luma_coding_block_size_minus3", sps->Log2MinLumaCbSizeMinus3, c->in.log2_min_cu - 3u);
   d12v_hdr_ck(k, c->name, "log2_diff_max_min_luma_coding_block_size", sps->Log2DiffMaxMinLumaCbSize,
               c->in.log2_max_cu - c->in.log2_min_cu);
   d12v_hdr_ck(k, c->name, "log2_min_luma_transform_block_size_minus2", sps->Log2MinLumaTbSizeMinus2, c->in.log2_min_tu - 2u);
   d12v_hdr_ck(k, c->name, "log2_diff_max_min_luma_transform_block_size", sps->Log2DiffMaxMinLumaTbSize,
               c->in.log2_max_tu - c->in.log2_min_tu);
   d12v_hdr_ck(k, c->name, "max_transform_hierarchy_depth_inter", sps->MaxTransformHierarchyDepthInter, c->in.depth_inter);
   d12v_hdr_ck(k, c->name, "max_transform_hierarchy_depth_intra", sps->MaxTransformHierarchyDepthIntra, c->in.depth_intra);
   d12v_hdr_ck(k, c->name, "scaling_list_enabled_flag", sps->ScalingListEnabled, 0);
   d12v_hdr_ck(k, c->name, "amp_enabled_flag", sps->AmpEnabled, c->in.amp);
   d12v_hdr_ck(k, c->name, "sample_adaptive_offset_enabled_flag", sps->SaoEnabled, c->in.sao);
   d12v_hdr_ck(k, c->name, "pcm_enabled_flag", sps->PcmEnabled, 0);
   d12v_hdr_ck(k, c->name, "num_short_term_ref_pic_sets", sps->NumShortTermRps, 0);
   d12v_hdr_ck(k, c->name, "long_term_ref_pics_present_flag", sps->LongTermPicsPresent, c->in.long_term);
   d12v_hdr_ck(k, c->name, "sps_temporal_mvp_enabled_flag", sps->TemporalMvpEnabled, 0);
   d12v_hdr_ck(k, c->name, "strong_intra_smoothing_enabled_flag", sps->StrongIntraSmoothing, 0);
   d12v_hdr_ck(k, c->name, "vui_parameters_present_flag", sps->VuiPresent, 0);
   d12v_hdr_ck(k, c->name, "sps_extension_present_flag", sps->ExtensionPresent, 0);
   d12v_hdr_ck(k, c->name, "pps_pic_parameter_set_id", pps->PpsId, 0);
   d12v_hdr_ck(k, c->name, "pps_seq_parameter_set_id", pps->SpsId, 0);
   d12v_hdr_ck(k, c->name, "dependent_slice_segments_enabled_flag", pps->DependentSliceSegmentsEnabled, 0);
   d12v_hdr_ck(k, c->name, "output_flag_present_flag", pps->OutputFlagPresent, 0);
   d12v_hdr_ck(k, c->name, "num_extra_slice_header_bits", pps->NumExtraSliceHeaderBits, 0);
   d12v_hdr_ck(k, c->name, "sign_data_hiding_enabled_flag", pps->SignDataHidingEnabled, 0);
   d12v_hdr_ck(k, c->name, "cabac_init_present_flag", pps->CabacInitPresent, 1);
   d12v_hdr_ck(k, c->name, "num_ref_idx_l0_default_active_minus1", pps->NumRefIdxL0DefaultActiveMinus1, 0);
   d12v_hdr_ck(k, c->name, "num_ref_idx_l1_default_active_minus1", pps->NumRefIdxL1DefaultActiveMinus1, 0);
   d12v_hdr_ck(k, c->name, "init_qp_minus26", pps->InitQpMinus26, 0);
   d12v_hdr_ck(k, c->name, "constrained_intra_pred_flag", pps->ConstrainedIntraPred, c->in.constrained_intra);
   d12v_hdr_ck(k, c->name, "transform_skip_enabled_flag", pps->TransformSkipEnabled, c->in.transform_skip);
   d12v_hdr_ck(k, c->name, "cu_qp_delta_enabled_flag", pps->CuQpDeltaEnabled, 1);
   d12v_hdr_ck(k, c->name, "diff_cu_qp_delta_depth", pps->DiffCuQpDeltaDepth, 0);
   d12v_hdr_ck(k, c->name, "pps_cb_qp_offset", pps->CbQpOffset, 0);
   d12v_hdr_ck(k, c->name, "pps_cr_qp_offset", pps->CrQpOffset, 0);
   d12v_hdr_ck(k, c->name, "pps_slice_chroma_qp_offsets_present_flag", pps->SliceChromaQpOffsetsPresent, 1);
   d12v_hdr_ck(k, c->name, "weighted_pred_flag", pps->WeightedPred, 0);
   d12v_hdr_ck(k, c->name, "weighted_bipred_flag", pps->WeightedBipred, 0);
   d12v_hdr_ck(k, c->name, "transquant_bypass_enabled_flag", pps->TransquantBypassEnabled, 0);
   d12v_hdr_ck(k, c->name, "tiles_enabled_flag", pps->TilesEnabled, 0);
   d12v_hdr_ck(k, c->name, "entropy_coding_sync_enabled_flag", pps->EntropyCodingSyncEnabled, 0);
   d12v_hdr_ck(k, c->name, "pps_loop_filter_across_slices_enabled_flag", pps->LoopFilterAcrossSlicesEnabled,
               c->in.loop_filter_across_slices);
   d12v_hdr_ck(k, c->name, "deblocking_filter_control_present_flag", pps->DeblockingFilterControlPresent, 1);
   d12v_hdr_ck(k, c->name, "deblocking_filter_override_enabled_flag", pps->DeblockingFilterOverrideEnabled, 0);
   d12v_hdr_ck(k, c->name, "pps_deblocking_filter_disabled_flag", pps->DeblockingFilterDisabled, 0);
   d12v_hdr_ck(k, c->name, "pps_beta_offset_div2", pps->BetaOffsetDiv2, 0);
   d12v_hdr_ck(k, c->name, "pps_tc_offset_div2", pps->TcOffsetDiv2, 0);
   d12v_hdr_ck(k, c->name, "pps_scaling_list_data_present_flag", pps->PpsScalingListPresent, 0);
   d12v_hdr_ck(k, c->name, "lists_modification_present_flag", pps->ListsModificationPresent, c->in.long_term);
   d12v_hdr_ck(k, c->name, "log2_parallel_merge_level_minus2", pps->Log2ParallelMergeLevelMinus2, 0);
   d12v_hdr_ck(k, c->name, "slice_segment_header_extension_present_flag", pps->SliceSegmentHeaderExtensionPresent, 0);
   d12v_hdr_ck(k, c->name, "pps_extension_present_flag", pps->ExtensionPresent, 0);
}

/* 四组配置：venc_h264_cqp（High、CABAC、自适应 8×8、POC 类型 2、1280×720，level 3.1）、
 * venc_h264_cbr（Main、CAVLC、受限帧内预测、POC 类型 0、长度位 0/2、PPS 编号 1、1920×1080，level 4，
 * 下边裁 8 行）、venc_hevc_cqp（Main、SAO 开、本驱动的配置 CU 8～64、TU 4～32、深度 0/0，
 * SubregionBlockPixelsSize 8，1280×720 不裁剪，level 3.1）与 venc_hevc_cbr（SAO 关、关闭跨片环路滤波、
 * 电脑 NVIDIA 显卡协商出的 CU 16～32、深度 3/3 与 AMP，SubregionBlockPixelsSize 32，1920×1080 编成
 * 1088 行并下边裁 8 行，level 4）。期望值按期望值表的式子手算。 */
static int
d12v_vpure_headers(char *out, size_t n)
{
   static const D12V_H264_HDR_WANT h264[2] = {
      { "h264_cqp", { 100u, 31u, 0u, 0u, 1280u, 720u, 4u, 2u, 5u, 1u, 1u, 0u, 1u, 1u }, 80u, 45u, 0u, 0u, 1280u, 720u },
      { "h264_cbr", { 77u, 40u, 0u, 1u, 1920u, 1080u, 0u, 0u, 2u, 1u, 0u, 1u, 0u, 1u }, 120u, 68u, 1u, 4u, 1920u, 1080u },
   };
   static const D12V_HEVC_HDR_WANT hevc[2] = {
      { "hevc_cqp", { 1u, 0u, 93u, 1280u, 720u, 8u, 3u, 6u, 2u, 5u, 0u, 0u, 0u, 1u, 0u, 0u, 0u, 1u, 4u, 1u, 1u, 0u },
        1280u, 720u, 0u, 0u, 0u },
      { "hevc_cbr", { 1u, 0u, 120u, 1920u, 1080u, 32u, 4u, 5u, 2u, 5u, 3u, 3u, 1u, 0u, 0u, 0u, 0u, 0u, 4u, 1u, 1u, 0u },
        1920u, 1088u, 1u, 0u, 4u },
   };
   HPHE_SPS sps, vps_ptl; /* 每组读回前整体清零 */
   HPHE_PPS pps;
   D12V_HDR_CK k;

   memset(&k, 0, sizeof(k));
   out[0] = '\0';
   for (unsigned i = 0; i < 2u; i++)
      d12v_vpure_h264_hdr(&h264[i], &k);
   for (unsigned i = 0; i < 2u; i++)
      d12v_vpure_hevc_hdr(&hevc[i], &k, &sps, &vps_ptl, &pps);
   if (k.bad != 0u)
      snprintf(out, n, "%u mismatch(es), first: %s; ", k.bad, k.first);
   d12v_pure_put(out, n, "configs=h264_cqp,h264_cbr,hevc_cqp,hevc_cbr fields=%u mismatches=%u", k.fields, k.bad);
   return k.bad == 0u;
}

/* 白块与 75% 红块在 BT.601 有限、BT.709 有限、BT.601 全幅三种矩阵下的 NV12 → BGRA 参照：先 RGB → YCbCr
 * （VprRgbToYuv），再经 d12v_pure_vp_through 回到 RGB。期望与解码探针单测 vdecprobe_test.c 的
 * TestVpMatrix601Limited、TestVpMatrix709Limited、TestVpMatrixFullRange、TestVpMatrix601Full 同名用例相同。
 * 另按 d12v_pure_vp_expect 核两个配置的块中心：vproc_nv12_bgra_601 的 (12,4) 是白块、(28,4) 是红块、
 * (8,4) 在块边上不判；vproc_nv12_out（BGRA → NV12）的 (28,4) 是红块的 BT.601 有限范围 YCbCr。 */
static int
d12v_vpure_vp_reference(char *out, size_t n)
{
   static const struct {
      const char *what;
      int matrix, full;
      uint32_t rgb_in[3];
      uint8_t yuv[3];
      uint8_t rgb[3];
   } k[] = {
      { "601_limited_white", VPR_M601, VPR_LIMITED, { 255u, 255u, 255u }, { 235u, 128u, 128u }, { 255u, 255u, 255u } },
      { "601_limited_red", VPR_M601, VPR_LIMITED, { 191u, 0u, 0u }, { 65u, 100u, 212u }, { 191u, 0u, 1u } },
      { "709_limited_white", VPR_M709, VPR_LIMITED, { 255u, 255u, 255u }, { 235u, 128u, 128u }, { 255u, 255u, 255u } },
      { "709_limited_red", VPR_M709, VPR_LIMITED, { 191u, 0u, 0u }, { 51u, 109u, 212u }, { 191u, 0u, 1u } },
      { "601_full_white", VPR_M601, VPR_FULL, { 255u, 255u, 255u }, { 255u, 128u, 128u }, { 255u, 255u, 255u } },
      { "601_full_red", VPR_M601, VPR_FULL, { 191u, 0u, 0u }, { 57u, 96u, 224u }, { 192u, 0u, 0u } },
   };
   static const struct {
      int nv12_out;
      UINT x, y;
      int judged;
      uint8_t want[3];
   } px[] = {
      { 0, 12u, 4u, 1, { 255u, 255u, 255u } },
      { 0, 28u, 4u, 1, { 191u, 0u, 1u } },
      { 0, 8u, 4u, 0, { 0u, 0u, 0u } },
      { 1, 28u, 4u, 1, { 65u, 100u, 212u } },
   };
   D12V_VP_CFG cfg[2];
   unsigned bad = 0;
   char first[160] = "";

   out[0] = '\0';
   for (size_t i = 0; i < sizeof(k) / sizeof(k[0]); i++) {
      uint8_t yuv[3], rgb[3];

      VprRgbToYuv(k[i].rgb_in[0], k[i].rgb_in[1], k[i].rgb_in[2], k[i].matrix, k[i].full, &yuv[0], &yuv[1], &yuv[2]);
      d12v_pure_vp_through(DXGI_FORMAT_NV12, k[i].matrix, k[i].full, k[i].rgb_in[0], k[i].rgb_in[1], k[i].rgb_in[2],
                           rgb);
      if (memcmp(yuv, k[i].yuv, 3) != 0 || memcmp(rgb, k[i].rgb, 3) != 0) {
         if (bad++ == 0u)
            snprintf(first, sizeof(first), "%s yuv=%u,%u,%u rgb=%u,%u,%u want yuv=%u,%u,%u rgb=%u,%u,%u", k[i].what,
                     yuv[0], yuv[1], yuv[2], rgb[0], rgb[1], rgb[2], k[i].yuv[0], k[i].yuv[1], k[i].yuv[2], k[i].rgb[0],
                     k[i].rgb[1], k[i].rgb[2]);
      }
      d12v_pure_put(out, n, "%s%s=%u,%u,%u->%u,%u,%u", i == 0 ? "" : " ", k[i].what, yuv[0], yuv[1], yuv[2], rgb[0],
                    rgb[1], rgb[2]);
   }
   d12v_pure_vp_cfg(&cfg[0], "vproc_nv12_bgra_601", DXGI_FORMAT_NV12, DXGI_FORMAT_B8G8R8A8_UNORM, 64u, 64u, 64u, 64u,
                    VPR_M601, VPR_LIMITED);
   d12v_pure_vp_cfg(&cfg[1], "vproc_nv12_out", DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_FORMAT_NV12, 64u, 64u, 64u, 64u,
                    VPR_M601, VPR_LIMITED);
   for (size_t i = 0; i < sizeof(px) / sizeof(px[0]); i++) {
      uint8_t e[3] = { 0u, 0u, 0u };
      const int judged = d12v_pure_vp_expect(&cfg[px[i].nv12_out], 0.0f, 1.0f, px[i].x, px[i].y, e);

      if (judged != px[i].judged || (judged && memcmp(e, px[i].want, 3) != 0)) {
         if (bad++ == 0u)
            snprintf(first, sizeof(first), "%s (%u,%u) judged=%d expect=%u,%u,%u want judged=%d %u,%u,%u",
                     cfg[px[i].nv12_out].name, px[i].x, px[i].y, judged, e[0], e[1], e[2], px[i].judged,
                     px[i].want[0], px[i].want[1], px[i].want[2]);
      }
      d12v_pure_put(out, n, " %s(%u,%u)=%s%u,%u,%u", cfg[px[i].nv12_out].name, px[i].x, px[i].y,
                    judged ? "" : "not_judged:", e[0], e[1], e[2]);
   }
   if (bad != 0u) {
      char tail[1024];

      snprintf(tail, sizeof(tail), "%s", out);
      snprintf(out, n, "%u mismatch(es), first: %s; %s", bad, first, tail);
   }
   return bad == 0u;
}

/* ---- -vaux：时间戳的换算 ---------------------------------------------------------
 * GPU 时间戳按所在队列的 GetTimestampFrequency 换成微秒；GetClockCalibration 同一时刻采 GPU 时间戳与
 * CPU 的 QueryPerformanceCounter，据此把一个 GPU 时间戳换成 CPU 时间轴上的微秒，再与直接队列两次校准的
 * CPU 时刻比。整数运算：先除后乘、余数另算，避免 ticks × 1,000,000 溢出 64 位。 */

/* ticks 个 freq Hz 的计数换成微秒（向零取整）；freq 为 0 时返回 0 */
static UINT64
d12v_pure_ticks_us(UINT64 ticks, UINT64 freq)
{
   if (freq == 0u)
      return 0u;
   return ticks / freq * 1000000u + ticks % freq * 1000000u / freq;
}

/* 同一队列的两个时间戳之差换成微秒。后一个小于前一个或频率为 0 时返回 0（*us 写 0）。 */
static int
d12v_pure_ts_us(UINT64 freq, UINT64 t0, UINT64 t1, UINT64 *us)
{
   *us = 0u;
   if (freq == 0u || t1 < t0)
      return 0;
   *us = d12v_pure_ticks_us(t1 - t0, freq);
   return 1;
}

/* 按一次校准（cal_gpu 与 cal_cpu 同一时刻）把 GPU 时间戳 ts 换成 CPU 时间轴上的微秒 */
static INT64
d12v_pure_ts_cpu_us(UINT64 ts, UINT64 cal_gpu, UINT64 gpu_freq, UINT64 cal_cpu, UINT64 cpu_freq)
{
   const INT64 base = (INT64)d12v_pure_ticks_us(cal_cpu, cpu_freq);

   if (ts >= cal_gpu)
      return base + (INT64)d12v_pure_ticks_us(ts - cal_gpu, gpu_freq);
   return base - (INT64)d12v_pure_ticks_us(cal_gpu - ts, gpu_freq);
}

/* at 落在 [lo − tol, hi + tol] 之内时返回 1（单位相同，都是微秒） */
static int
d12v_pure_ts_in_window(INT64 at, INT64 lo, INT64 hi, INT64 tol)
{
   return at >= lo - tol && at <= hi + tol;
}

/* 解码统计查询的结果：D3D12_QUERY_DATA_VIDEO_DECODE_STATISTICS 32 字节（Status 4 字节后补 4 字节、
 * NumMacroblocksAffected 8 字节、FrameRate 8 字节、BitRate 4 字节、末尾补 4 字节），Status 的五个取值
 * 0～4（SDK d3d12video.h 的 D3D12_VIDEO_DECODE_STATUS）。偏移按 C 的对齐规则推出。 */
static int
d12v_vpure_stats_layout(char *out, size_t n)
{
   static const struct {
      const char *name;
      int got, want;
   } st[] = {
      { "OK", (int)D3D12_VIDEO_DECODE_STATUS_OK, 0 },
      { "CONTINUE", (int)D3D12_VIDEO_DECODE_STATUS_CONTINUE, 1 },
      { "CONTINUE_SKIP_DISPLAY", (int)D3D12_VIDEO_DECODE_STATUS_CONTINUE_SKIP_DISPLAY, 2 },
      { "RESTART", (int)D3D12_VIDEO_DECODE_STATUS_RESTART, 3 },
      { "RATE_EXCEEDED", (int)D3D12_VIDEO_DECODE_STATUS_RATE_EXCEEDED, 4 },
   };
   const size_t size = sizeof(D3D12_QUERY_DATA_VIDEO_DECODE_STATISTICS);
   const size_t o_mb = offsetof(D3D12_QUERY_DATA_VIDEO_DECODE_STATISTICS, NumMacroblocksAffected);
   const size_t o_fr = offsetof(D3D12_QUERY_DATA_VIDEO_DECODE_STATISTICS, FrameRate);
   const size_t o_br = offsetof(D3D12_QUERY_DATA_VIDEO_DECODE_STATISTICS, BitRate);
   int ok = size == 32u && o_mb == 8u && o_fr == 16u && o_br == 24u;

   out[0] = '\0';
   for (size_t i = 0; i < sizeof(st) / sizeof(st[0]); i++)
      ok = ok && st[i].got == st[i].want;
   d12v_pure_put(out, n, "%ssize=%zu(want 32) NumMacroblocksAffected@%zu(8) FrameRate@%zu(16) BitRate@%zu(24)",
                 ok ? "" : "mismatch; ", size, o_mb, o_fr, o_br);
   for (size_t i = 0; i < sizeof(st) / sizeof(st[0]); i++)
      d12v_pure_put(out, n, " %s=%d(%d)", st[i].name, st[i].got, st[i].want);
   return ok;
}

/* 时间戳换算：24,000,000 Hz 下 1,000 → 25,000 为 1000 µs，相等为 0 µs，后一个小于前一个判失败；
 * 窗 [5,000,000, 5,020,000] µs、容差 10,000 µs 的两条边界两侧各一例；校准点 GPU 1,000（24 MHz）与
 * CPU 50,000,000（10 MHz，即 5,000,000 µs）下 GPU 25,000 → 5,001,000 µs，GPU 1,000 而校准点 25,000 →
 * 4,999,000 µs。 */
static int
d12v_vpure_ts_window(char *out, size_t n)
{
   static const struct {
      UINT64 t0, t1;
      int ok;
      UINT64 us;
   } d[] = { { 1000u, 25000u, 1, 1000u }, { 1000u, 1000u, 1, 0u }, { 25000u, 1000u, 0, 0u } };
   static const struct {
      INT64 at;
      int in;
   } w[] = { { 4990000, 1 }, { 4989999, 0 }, { 5030000, 1 }, { 5030001, 0 } };
   static const struct {
      UINT64 ts, cal_gpu;
      INT64 want;
   } cv[] = { { 25000u, 1000u, 5001000 }, { 1000u, 25000u, 4999000 } };
   unsigned bad = 0;
   char first[160] = "";

   out[0] = '\0';
   for (size_t i = 0; i < sizeof(d) / sizeof(d[0]); i++) {
      UINT64 us = 0;
      const int ok = d12v_pure_ts_us(24000000u, d[i].t0, d[i].t1, &us);

      if (ok != d[i].ok || us != d[i].us) {
         if (bad++ == 0u)
            snprintf(first, sizeof(first), "ts %llu->%llu ok=%d us=%llu want ok=%d us=%llu", (unsigned long long)d[i].t0,
                     (unsigned long long)d[i].t1, ok, (unsigned long long)us, d[i].ok, (unsigned long long)d[i].us);
      }
      d12v_pure_put(out, n, "%s%llu->%llu=%s%llu", i ? " " : "", (unsigned long long)d[i].t0,
                    (unsigned long long)d[i].t1, ok ? "" : "fail:", (unsigned long long)us);
   }
   for (size_t i = 0; i < sizeof(w) / sizeof(w[0]); i++) {
      const int in = d12v_pure_ts_in_window(w[i].at, 5000000, 5020000, 10000);

      if (in != w[i].in && bad++ == 0u)
         snprintf(first, sizeof(first), "window at=%lld in=%d want %d", (long long)w[i].at, in, w[i].in);
      d12v_pure_put(out, n, " at%lld=%s", (long long)w[i].at, in ? "in" : "out");
   }
   for (size_t i = 0; i < sizeof(cv) / sizeof(cv[0]); i++) {
      const INT64 got = d12v_pure_ts_cpu_us(cv[i].ts, cv[i].cal_gpu, 24000000u, 50000000u, 10000000u);

      if (got != cv[i].want && bad++ == 0u)
         snprintf(first, sizeof(first), "cpu_us ts=%llu cal=%llu got %lld want %lld", (unsigned long long)cv[i].ts,
                  (unsigned long long)cv[i].cal_gpu, (long long)got, (long long)cv[i].want);
      d12v_pure_put(out, n, " cpu_us(%llu@%llu)=%lld", (unsigned long long)cv[i].ts, (unsigned long long)cv[i].cal_gpu,
                    (long long)got);
   }
   if (bad != 0u) {
      char tail[1024];

      snprintf(tail, sizeof(tail), "%s", out);
      snprintf(out, n, "%u mismatch(es), first: %s; %s", bad, first, tail);
   }
   return bad == 0u;
}

/* 本驱动适配器上视频架构 IOCoherent 的期望：(进程机器码, 宿主机器码) → 0 或 1 */
static int
d12v_vpure_arch_iocoherent(char *out, size_t n)
{
   static const struct {
      const char *name;
      USHORT proc, host;
      int want;
   } cases[] = {
      /* 驱动第 46 类在三个架构实体均返回 IOCoherent = TRUE，D3D12Core.dll 绕过第 46 类的
       * 架构组合也直接写 1，全部 (进程, 宿主) 组合均期望 1 */
      { "arm64/arm64", IMAGE_FILE_MACHINE_ARM64, IMAGE_FILE_MACHINE_ARM64, 1 },
      { "i386/arm64", IMAGE_FILE_MACHINE_I386, IMAGE_FILE_MACHINE_ARM64, 1 },
      { "amd64/arm64", IMAGE_FILE_MACHINE_AMD64, IMAGE_FILE_MACHINE_ARM64, 1 },
      /* x64 宿主上的 64 位与 32 位进程，以及 ARM32 组合 */
      { "amd64/amd64", IMAGE_FILE_MACHINE_AMD64, IMAGE_FILE_MACHINE_AMD64, 1 },
      { "i386/amd64", IMAGE_FILE_MACHINE_I386, IMAGE_FILE_MACHINE_AMD64, 1 },
      { "armnt/arm64", IMAGE_FILE_MACHINE_ARMNT, IMAGE_FILE_MACHINE_ARM64, 1 },
   };
   int ok = 1;

   out[0] = '\0';
   for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
      const int got = d12v_pure_arch_iocoherent(cases[i].proc, cases[i].host);

      if (got != cases[i].want && ok) {
         ok = 0;
         snprintf(out, n, "%s(0x%04x,0x%04x) got=%d want=%d; ", cases[i].name, (unsigned)cases[i].proc,
                  (unsigned)cases[i].host, got, cases[i].want);
      }
      d12v_pure_put(out, n, "%s%s=%d", i ? " " : "", cases[i].name, got);
   }
   return ok;
}

/* -vpure 的项，按运行次序。check 见上文的约定。 */
/* ---- 解码统计的坏帧 ----------------------------------------------------------------
 * 由一帧好的 H.264 码流（各片以 00 00 01 开头、首尾相接，片表与之对应）造一种坏帧。
 * must 为 1 的候选，错误在片表或片头上，提交之前就能判出：本驱动上要求 Status 不为 0。
 * must 为 0 的候选，片头完好而片数据缺损，或缺失的片从片头看不出；能不能检出由解码核
 * 决定，厂商用户态与本驱动在 RK3588 上都关着 CABAC 的出错检测，因此只打印读数。 */
enum {
   D12V_BAD_INVERTED = 0, /* 第一片的片数据中间 16 字节取反 */
   D12V_BAD_TRUNCATED,    /* 只留第一片的前一半，片表同样写一半 */
   D12V_BAD_FIRST_MB,     /* 第一片的 first_mb_in_slice 取 300：越过 320x240 的末尾 */
   D12V_BAD_SLICE_TYPE,   /* 第一片的 slice_type 取 10（没有定义） */
   D12V_BAD_SLICE_BYTES,  /* 只留第一片的前一半，片表仍写整片的字节数 */
   D12V_BAD_DROP_FIRST,   /* 去掉第一片 */
   D12V_BAD_DROP_MIDDLE,  /* 去掉第二片 */
   D12V_BAD_DROP_LAST,    /* 去掉最后一片 */
   D12V_BAD_START_CODE,   /* 第二片的起始码写成 00 00 00，片表不变 */
   D12V_BAD_CUT_MIDDLE,   /* 第二片只留前 16 字节，后面的片接上来 */
   D12V_BAD_N
};

typedef struct D12V_BAD_DESC {
   const char *name;
   unsigned min_slices; /* 源帧至少要有的片数 */
   int must;
} D12V_BAD_DESC;

static const D12V_BAD_DESC d12v_bad_desc[D12V_BAD_N] = {
   { "inverted", 1u, 0 },    { "truncated", 1u, 0 },    { "first_mb", 1u, 1 },   { "slice_type", 1u, 1 },
   { "slice_bytes", 1u, 1 }, { "drop_first", 2u, 1 },   { "drop_middle", 3u, 0 }, { "drop_last", 2u, 0 },
   { "start_code", 2u, 1 },  { "cut_middle", 3u, 0 },
};

/* 两段向量各造哪几种坏帧：main 每帧一片（CABAC），high 每帧四片（CAVLC） */
static const unsigned d12v_bad_main[] = { D12V_BAD_INVERTED, D12V_BAD_TRUNCATED, D12V_BAD_FIRST_MB,
                                          D12V_BAD_SLICE_TYPE, D12V_BAD_SLICE_BYTES };
static const unsigned d12v_bad_high[] = { D12V_BAD_INVERTED,    D12V_BAD_TRUNCATED,  D12V_BAD_DROP_FIRST,
                                          D12V_BAD_DROP_MIDDLE, D12V_BAD_DROP_LAST,  D12V_BAD_START_CODE,
                                          D12V_BAD_CUT_MIDDLE };

static const unsigned *
d12v_pure_bad_list(const char *segment, unsigned *n)
{
   *n = 0;
   if (strcmp(segment, "main") == 0) {
      *n = (unsigned)(sizeof(d12v_bad_main) / sizeof(d12v_bad_main[0]));
      return d12v_bad_main;
   }
   if (strcmp(segment, "high") == 0) {
      *n = (unsigned)(sizeof(d12v_bad_high) / sizeof(d12v_bad_high[0]));
      return d12v_bad_high;
   }
   return NULL;
}

/* 造一种坏帧：写 dst（容量 cap）、*out_bytes 与 out_sl、*out_n；note 写改了什么。源帧不合
 * 这一种的前提时回 0，note 写原因。 */
static int
d12v_pure_h264_bad(unsigned kind, const uint8_t *src, UINT bytes, const DXVA_Slice_H264_Short *sl, UINT n,
                   uint8_t *dst, UINT cap, UINT *out_bytes, DXVA_Slice_H264_Short *out_sl, UINT *out_n, char *note,
                   size_t notecap)
{
   const UINT loc = n != 0u ? sl[0].BSNALunitDataLocation : 0u;
   const UINT len = n != 0u ? sl[0].SliceBytesInBuffer : 0u;

   note[0] = '\0';
   if (kind >= D12V_BAD_N || n < d12v_bad_desc[kind].min_slices || bytes + 2u > cap || len < 64u ||
       (UINT64)loc + len > bytes) {
      d12v_pure_put(note, notecap, "kind=%u slices=%u bytes=%u slice0=%u+%u do not fit", kind, n, bytes, loc, len);
      return 0;
   }
   memcpy(dst, src, bytes);
   memcpy(out_sl, sl, n * sizeof(*sl));
   *out_bytes = bytes;
   *out_n = n;
   switch (kind) {
   case D12V_BAD_INVERTED: {
      const UINT mid = loc + len / 2u - 8u;

      for (UINT i = 0; i < 16u; i++)
         dst[mid + i] = (uint8_t)~dst[mid + i];
      d12v_pure_put(note, notecap, "inverted=%u..%u", mid, mid + 15u);
      return 1;
   }
   case D12V_BAD_TRUNCATED:
   case D12V_BAD_SLICE_BYTES:
      if (kind == D12V_BAD_TRUNCATED)
         out_sl[0].SliceBytesInBuffer = len / 2u;
      *out_n = 1u;
      *out_bytes = loc + len / 2u;
      d12v_pure_put(note, notecap, "slice_bytes=%u kept=%u table=%u", len, len / 2u,
                    (UINT)out_sl[0].SliceBytesInBuffer);
      return 1;
   case D12V_BAD_FIRST_MB:
      /* 源帧的片头以 1（first_mb_in_slice 0）起头；NAL 头之后插 00 96，与这一位合成 300 的 ue 码
       * （八个 0 加 100101101），其后的片头不动、仍按字节对齐 */
      if ((src[loc + 4u] & 0x80u) == 0u) {
         d12v_pure_put(note, notecap, "slice header byte 0x%02x is not first_mb_in_slice 0", src[loc + 4u]);
         return 0;
      }
      dst[loc + 4u] = 0x00u;
      dst[loc + 5u] = 0x96u;
      memcpy(dst + loc + 6u, src + loc + 4u, bytes - (loc + 4u));
      out_sl[0].SliceBytesInBuffer = len + 2u;
      for (UINT i = 1; i < n; i++)
         out_sl[i].BSNALunitDataLocation += 2u;
      *out_bytes = bytes + 2u;
      d12v_pure_put(note, notecap, "inserted=%u..%u bytes=00 96 first_mb_in_slice=300", loc + 4u, loc + 5u);
      return 1;
   case D12V_BAD_SLICE_TYPE:
      /* 1（first_mb_in_slice 0）加 0001000（slice_type 7）→ 1 加 0001011（slice_type 10） */
      if (src[loc + 4u] != 0x88u) {
         d12v_pure_put(note, notecap, "slice header byte 0x%02x is not 0x88", src[loc + 4u]);
         return 0;
      }
      dst[loc + 4u] = 0x8Bu;
      d12v_pure_put(note, notecap, "byte=%u 0x88->0x8b slice_type=10", loc + 4u);
      return 1;
   case D12V_BAD_DROP_FIRST:
   case D12V_BAD_DROP_MIDDLE:
   case D12V_BAD_DROP_LAST:
   case D12V_BAD_CUT_MIDDLE: {
      const UINT victim = kind == D12V_BAD_DROP_FIRST ? 0u : kind == D12V_BAD_DROP_LAST ? n - 1u : 1u;
      const UINT keep = kind == D12V_BAD_CUT_MIDDLE ? 16u : 0u;
      UINT at = 0, m = 0;

      for (UINT i = 0; i < n; i++) {
         const UINT part = i == victim ? keep : (UINT)sl[i].SliceBytesInBuffer;

         if (part == 0u)
            continue;
         memcpy(dst + at, src + sl[i].BSNALunitDataLocation, part);
         out_sl[m] = sl[i];
         out_sl[m].BSNALunitDataLocation = at;
         out_sl[m].SliceBytesInBuffer = part;
         at += part;
         m++;
      }
      *out_bytes = at;
      *out_n = m;
      d12v_pure_put(note, notecap, "slice=%u of %u was %u byte(s), kept=%u; slices=%u bytes=%u", victim, n,
                    (UINT)sl[victim].SliceBytesInBuffer, keep, m, at);
      return 1;
   }
   default:
      dst[sl[1].BSNALunitDataLocation + 2u] = 0x00u;
      d12v_pure_put(note, notecap, "byte=%u 0x01->0x00 start code of slice 1", (UINT)sl[1].BSNALunitDataLocation + 2u);
      return 1;
   }
}

/* 坏帧的构造：两段向量第 0 帧（main 一片 298 字节，high 四片共 1806 字节）各造全部候选，核对
 * 码流字节数、片数、改动处的字节与"除改动处外与源帧相同"。 */
static int
d12v_vpure_h264_bad(char *out, size_t n)
{
   static const struct {
      const char *segment;
      unsigned kind;
      UINT bytes, slices, at;
      uint8_t value; /* at 处的字节 */
   } want[] = {
      { "main", D12V_BAD_INVERTED, 298u, 1u, 3u, 0x65u },    { "main", D12V_BAD_TRUNCATED, 149u, 1u, 4u, 0x88u },
      { "main", D12V_BAD_FIRST_MB, 300u, 1u, 5u, 0x96u },    { "main", D12V_BAD_SLICE_TYPE, 298u, 1u, 4u, 0x8Bu },
      { "main", D12V_BAD_SLICE_BYTES, 149u, 1u, 4u, 0x88u }, { "high", D12V_BAD_INVERTED, 1806u, 4u, 3u, 0x65u },
      { "high", D12V_BAD_TRUNCATED, 222u, 1u, 4u, 0x88u },   { "high", D12V_BAD_DROP_FIRST, 1362u, 3u, 5u, 0x60u },
      { "high", D12V_BAD_DROP_MIDDLE, 1381u, 3u, 449u, 0x2Eu }, { "high", D12V_BAD_DROP_LAST, 1353u, 3u, 4u, 0x88u },
      { "high", D12V_BAD_START_CODE, 1806u, 4u, 446u, 0x00u },  { "high", D12V_BAD_CUT_MIDDLE, 1397u, 4u, 465u, 0x2Eu },
   };
   static uint8_t src[4096], dst[4096];
   DXVA_Slice_H264_Short sl[8], bad[8];
   unsigned done = 0;

   out[0] = '\0';
   for (size_t w = 0; w < sizeof(want) / sizeof(want[0]); w++) {
      const VDV_SEGMENT *seg = NULL;
      UINT count = 0, bytes = 0, bb = 0, bn = 0;
      size_t pos = 0;
      char note[160];
      VPH_NAL nal;

      for (unsigned i = 0; i < VDV_SEGMENT_COUNT; i++)
         if (strcmp(k_vdv_segments[i].Name, want[w].segment) == 0)
            seg = &k_vdv_segments[i];
      memset(sl, 0, sizeof(sl));
      /* 第 0 帧：第一张 IDR 图像的各片，改排成三字节起始码、首尾相接 */
      while (seg != NULL && VphNextNal(seg->Data, seg->Bytes, &pos, &nal) != 0) {
         const UINT size = (UINT)(nal.End - nal.Header);

         if ((seg->Data[nal.Header] & 0x1Fu) != 5u) {
            if (count != 0u)
               break;
            continue;
         }
         if (count >= 8u || bytes + 3u + size > sizeof(src))
            break;
         sl[count].BSNALunitDataLocation = bytes;
         sl[count].SliceBytesInBuffer = 3u + size;
         src[bytes] = 0u;
         src[bytes + 1u] = 0u;
         src[bytes + 2u] = 1u;
         memcpy(src + bytes + 3u, seg->Data + nal.Header, size);
         bytes += 3u + size;
         count++;
      }
      memset(dst, 0xCD, sizeof(dst));
      if (count == 0u ||
          !d12v_pure_h264_bad(want[w].kind, src, bytes, sl, count, dst, sizeof(dst), &bb, bad, &bn, note,
                              sizeof(note))) {
         d12v_pure_put(out, n, "mismatch; segment=%s kind=%s was not built (slices=%u bytes=%u: %s)", want[w].segment,
                       d12v_bad_desc[want[w].kind].name, count, bytes, count != 0u ? note : "no IDR slice");
         return 0;
      }
      if (bb != want[w].bytes || bn != want[w].slices || dst[want[w].at] != want[w].value) {
         d12v_pure_put(out, n, "mismatch; segment=%s kind=%s bytes=%u(want %u) slices=%u(want %u) byte[%u]=0x%02x"
                               "(want 0x%02x) %s", want[w].segment, d12v_bad_desc[want[w].kind].name, bb,
                       want[w].bytes, bn, want[w].slices, want[w].at, dst[want[w].at], want[w].value, note);
         return 0;
      }
      d12v_pure_put(out, n, "%s%s/%s %s", done != 0u ? "; " : "", want[w].segment, d12v_bad_desc[want[w].kind].name,
                    note);
      done++;
   }
   return 1;
}

/* -via d3d12 的读回口径：按 d12v_pure_tex_size 与"高度按 32 取整"（开发板实测 ConfigurationFlags=0x3，含
 * HEIGHT_ALIGNMENT_MULTIPLE_32_REQUIRED）算纹理尺寸，按 d12v_dec_read 的紧凑排法造一层（行字节数 = 纹理宽 ×
 * 每样本字节数，色度在 纹理高 × 行字节数 处），经 d12v_pure_vconf_frame、VdcFrameCrop 与 VdcHashFrame 算可见区
 * 的 MD5。图样与期望取自编写者的脚本 readback_md5.py：8 位亮度 (7x + 13y + 1)、U (3c + 5r + 64)、
 * V (11c + 2r + 128)；10 位亮度同式取低 10 位、U (3c + 5r + 256)、V (11c + 2r + 512)，左移 6 位、低 6 位填
 * (x + y) 或 (c + r) 的杂位（证明取值时右移 6 位）；行里可见样本之外与纹理高之外填 0xCD。三例的纹理高取开发板
 * 实测：66×66 → 96、HEVC 编码 320×256（可见 320×240）→ 256、P010 640×360 → 384。 */
static uint8_t d12v_vconf_rb_buf[1280u * 384u * 3u / 2u];

static void
d12v_vconf_rb_fill(uint8_t *buf, UINT tex_w, UINT tex_h, UINT pitch, int ten)
{
   const size_t total = (size_t)pitch * tex_h + (size_t)pitch * (tex_h / 2u);
   uint8_t *const uv = buf + (size_t)pitch * tex_h;

   memset(buf, 0xCD, total);
   for (UINT y = 0; y < tex_h; y++) {
      uint8_t *row = buf + (size_t)y * pitch;

      for (UINT x = 0; x < tex_w; x++) {
         if (ten) {
            const unsigned s = (((7u * x + 13u * y + 1u) & 0x3FFu) << 6) | ((x + y) & 0x3Fu);

            row[2u * x] = (uint8_t)(s & 0xFFu);
            row[2u * x + 1u] = (uint8_t)(s >> 8);
         } else {
            row[x] = (uint8_t)((7u * x + 13u * y + 1u) & 0xFFu);
         }
      }
   }
   for (UINT r = 0; r < tex_h / 2u; r++) {
      uint8_t *row = uv + (size_t)r * pitch;

      for (UINT c = 0; c < tex_w / 2u; c++) {
         if (ten) {
            const unsigned su = (((3u * c + 5u * r + 256u) & 0x3FFu) << 6) | ((c + r) & 0x3Fu);
            const unsigned sv = (((11u * c + 2u * r + 512u) & 0x3FFu) << 6) | ((c + r) & 0x3Fu);

            row[4u * c] = (uint8_t)(su & 0xFFu);
            row[4u * c + 1u] = (uint8_t)(su >> 8);
            row[4u * c + 2u] = (uint8_t)(sv & 0xFFu);
            row[4u * c + 3u] = (uint8_t)(sv >> 8);
         } else {
            row[2u * c] = (uint8_t)((3u * c + 5u * r + 64u) & 0xFFu);
            row[2u * c + 1u] = (uint8_t)((11u * c + 2u * r + 128u) & 0xFFu);
         }
      }
   }
}

static int
d12v_vpure_vconf_readback(char *out, size_t n)
{
   static const struct {
      const char *name;
      DXGI_FORMAT fmt;
      UINT w, h;            /* 解码尺寸（子段的编码尺寸） */
      UINT flags;           /* DECODE_SUPPORT 的 ConfigurationFlags（开发板实测 0x3） */
      VDC_RECT crop;        /* 帧循环给的可见区 */
      UINT want_tex_h;
      const char *want_md5;
   } cases[] = {
      { "nv12-66x66", DXGI_FORMAT_NV12, 66u, 66u, 0x3u, { 0u, 0u, 66u, 66u }, 96u, "2d0cb6479581e9cb327ed01d9bbef6fc" },
      { "nv12-320x256-visible-320x240", DXGI_FORMAT_NV12, 320u, 256u, 0x3u, { 0u, 0u, 320u, 240u }, 256u,
        "fa02ccc1ef2404ae319fbb686bccf2cb" },
      { "p010-640x360", DXGI_FORMAT_P010, 640u, 360u, 0x3u, { 0u, 0u, 640u, 360u }, 384u,
        "e26427c2a65749d146baed480f878402" },
   };
   int ok = 1;

   out[0] = '\0';
   for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
      const int ten = cases[i].fmt == DXGI_FORMAT_P010;
      UINT tw = 0, th = 0, pitch;
      VDC_FRAME whole, vis;
      VDC_HASH hash;
      uint8_t digest[VPA_MD5_DIGEST_BYTES];
      char hex[VPA_MD5_HEX_BYTES];
      char why[160];
      int this_ok;

      d12v_pure_tex_size(cases[i].fmt, cases[i].w, cases[i].h, &tw, &th);
      if (cases[i].flags & D3D12_VIDEO_DECODE_CONFIGURATION_FLAG_HEIGHT_ALIGNMENT_MULTIPLE_32_REQUIRED)
         th = (th + 31u) & ~31u;
      pitch = tw * (ten ? 2u : 1u);
      if ((size_t)pitch * th * 3u / 2u > sizeof(d12v_vconf_rb_buf)) {
         snprintf(out, n, "%s: %ux%u pitch %u does not fit the %u-byte case buffer", cases[i].name, tw, th, pitch,
                  (unsigned)sizeof(d12v_vconf_rb_buf));
         return 0;
      }
      d12v_vconf_rb_fill(d12v_vconf_rb_buf, tw, th, pitch, ten);
      why[0] = '\0';
      if (!d12v_pure_vconf_frame(d12v_vconf_rb_buf, th, pitch, pitch, tw, th, ten ? VCR_FMT_P010 : VCR_FMT_NV12,
                                 &whole, why, sizeof(why))) {
         snprintf(out, n, "%s: %s", cases[i].name, why);
         return 0;
      }
      VdcFrameCrop(&whole, &cases[i].crop, &vis);
      VdcHashInit(&hash);
      VdcHashFrame(&hash, &vis, digest);
      VpaMd5Hex(digest, hex);
      this_ok = th == cases[i].want_tex_h && strcmp(hex, cases[i].want_md5) == 0;
      if (!this_ok && ok)
         d12v_pure_put(out, n, "mismatch at %s (want height %u md5 %s); ", cases[i].name, cases[i].want_tex_h,
                       cases[i].want_md5);
      ok = ok && this_ok;
      d12v_pure_put(out, n, "%s%s tex=%ux%u md5=%s", i ? " " : "", cases[i].name, tw, th, hex);
   }
   /* 两个平面的行字节数不同时不交出（色度起点按亮度的行字节数算，不同就算错） */
   {
      VDC_FRAME f;
      char why[160];
      const int refused = !d12v_pure_vconf_frame(d12v_vconf_rb_buf, 96u, 66u, 68u, 66u, 96u, VCR_FMT_NV12, &f, why,
                                                 sizeof(why));

      if (!refused && ok)
         d12v_pure_put(out, n, "; mismatch: row bytes 66 and 68 were accepted");
      ok = ok && refused;
      d12v_pure_put(out, n, " rows66/68=%s", refused ? "refused" : "accepted");
   }
   return ok;
}

/* -via d3d12 的小尺寸护栏：不是本驱动的适配器上解码宽或高小于 196 拒绝，本驱动的适配器上不拒。前四例拒绝、
 * 后四例放行；拒绝时原因写尺寸与 196。尺寸取电脑实测（NVIDIA 在 66×66、160×90 建堆时设备被移除，196×196 能解；
 * 320×180 是 vp90-2-21-resize_inter_320x180_5_1-2.webm 的最大尺寸）与开发板实测（本驱动 66×66、160×90 能解）。 */
static int
d12v_vpure_vconf_guard(char *out, size_t n)
{
   static const struct {
      uint32_t w, h;
      int own, want;
   } cases[] = {
      { 66u, 66u, 0, 0 },    { 160u, 90u, 0, 0 },   { 320u, 180u, 0, 0 }, { 195u, 4096u, 0, 0 },
      { 196u, 196u, 0, 1 },  { 352u, 240u, 0, 1 },  { 66u, 66u, 1, 1 },   { 160u, 90u, 1, 1 },
   };
   int ok = 1;

   out[0] = '\0';
   for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
      char why[256];
      char size[32];
      int got;
      int this_ok;

      why[0] = '\0';
      got = d12v_pure_vconf_guard(cases[i].w, cases[i].h, cases[i].own, why, sizeof(why));
      snprintf(size, sizeof(size), "%ux%u", (unsigned)cases[i].w, (unsigned)cases[i].h);
      this_ok = got == cases[i].want &&
                (got || (strstr(why, size) != NULL && strstr(why, "196") != NULL));
      if (!this_ok && ok)
         d12v_pure_put(out, n, "mismatch at %s own=%d got=%d want=%d why=\"%s\"; ", size, cases[i].own, got,
                       cases[i].want, why);
      ok = ok && this_ok;
      d12v_pure_put(out, n, "%s%s/own%d=%s", i ? " " : "", size, cases[i].own, got ? "allow" : "refuse");
   }
   return ok;
}

/* -via d3d12 的 profile 与输出格式：帧循环的六种选择（VcrPickProfile 按格式、profile、位深与色度格式选）逐行
 * 映射到 D3D12 的 profile GUID 与 DXGI_FORMAT，AV1 的 8 位与 10 位各一行；表外的取值返回失败。GUID 第一段取
 * 开发板 -d3d11caps 报出的六个 GUID 与 um\d3d12video.h 的定义。 */
static int
d12v_vpure_vconf_profile(char *out, size_t n)
{
   static const struct {
      const char *name;
      uint32_t codec, profile, depth, chroma;
      uint32_t want_data1;
      DXGI_FORMAT want_fmt;
   } cases[] = {
      { "h264", VCF_CODEC_H264, 100u, 8u, 1u, 0x1b81be68u, DXGI_FORMAT_NV12 },
      { "hevc8", VCF_CODEC_HEVC, 1u, 8u, 1u, 0x5b11d51bu, DXGI_FORMAT_NV12 },
      { "hevc10", VCF_CODEC_HEVC, 2u, 10u, 1u, 0x107af0e0u, DXGI_FORMAT_P010 },
      { "vp9p0", VCF_CODEC_VP9, 0u, 8u, 1u, 0x463707f8u, DXGI_FORMAT_NV12 },
      { "vp9p2", VCF_CODEC_VP9, 2u, 10u, 1u, 0xa4c749efu, DXGI_FORMAT_P010 },
      { "av1-8", VCF_CODEC_AV1, 0u, 8u, 1u, 0xb8be4ccbu, DXGI_FORMAT_NV12 },
      { "av1-10", VCF_CODEC_AV1, 0u, 10u, 1u, 0xb8be4ccbu, DXGI_FORMAT_P010 },
   };
   int ok = 1;

   out[0] = '\0';
   for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
      VCR_PROFILE pick;
      GUID g;
      DXGI_FORMAT fmt = DXGI_FORMAT_UNKNOWN;
      char why[160];
      int mapped;
      int this_ok;

      memset(&g, 0, sizeof(g));
      why[0] = '\0';
      if (VcrPickProfile(cases[i].codec, cases[i].profile, cases[i].depth, cases[i].chroma, &pick, why, sizeof(why)) !=
          VCF_PASS) {
         snprintf(out, n, "%s: VcrPickProfile refused: %s", cases[i].name, why);
         return 0;
      }
      mapped = d12v_pure_vconf_profile(pick.Dxva, pick.Format, &g, &fmt);
      this_ok = mapped && g.Data1 == cases[i].want_data1 && fmt == cases[i].want_fmt;
      if (!this_ok && ok)
         d12v_pure_put(out, n, "mismatch at %s; ", cases[i].name);
      ok = ok && this_ok;
      d12v_pure_put(out, n, "%s%s=%08lx/%s", i ? " " : "", cases[i].name, (unsigned long)g.Data1,
                    fmt == DXGI_FORMAT_P010 ? "P010" : fmt == DXGI_FORMAT_NV12 ? "NV12" : "?");
   }
   /* 表外：没有选到 profile、输出格式不是 NV12 或 P010 */
   {
      GUID g;
      DXGI_FORMAT fmt = DXGI_FORMAT_UNKNOWN;
      const int none = d12v_pure_vconf_profile(VCR_DXVA_NONE, VCR_FMT_NV12, &g, &fmt);
      const int badfmt = d12v_pure_vconf_profile(VCR_DXVA_AV1_P0, 7u, &g, &fmt);

      if ((none || badfmt) && ok)
         d12v_pure_put(out, n, "; mismatch: an out-of-table value was mapped");
      ok = ok && !none && !badfmt;
      d12v_pure_put(out, n, " none=%s format7=%s", none ? "mapped" : "refused", badfmt ? "mapped" : "refused");
   }
   return ok;
}

/* H.264 长期参考能力期望与片头 LTR/MMCO 核对的纯逻辑自测。 */
static int
d12v_vpure_h264_ltr(char *out, size_t n)
{
   /* POC2 IDR（nal_hdr=0x65, first_mb=0(1), slice_type=2(011), pps=0(1), frame_num=0(8b),
    * idr_pic_id=0(1), no_out=0(0), ltr=1(1)）：1 011 1 00000000 1 0 1 00000 -> 0xB8 0x05 0x80 */
   static const uint8_t idr_ltr[] = { 0x00u, 0x00u, 0x00u, 0x01u, 0x65u, 0xB8u, 0x05u, 0x80u };
   static const uint8_t idr_no_ltr[] = { 0x00u, 0x00u, 0x00u, 0x01u, 0x65u, 0xB8u, 0x04u, 0x80u };
   /* POC2 P（nal_hdr=0x61, first_mb=0(1), slice_type=0(1), pps=0(1), frame_num=1(00000001),
    * ovr=0(0), l0_flag=1(1), idc=2(011), ltpn=0(1), end=3(00100), adaptive=1(1),
    * op4(00101), param=1(010), op6(00111), param=0(1), end=0(1)）
    * 位串：111 00000001 0 1 011 1 00100 1 00101 010 00111 1 1 -> 42 位，补 6 个 0：
    * 11100000 00101011 10010010 01010100 01111100 00000000 -> 0xE0 0x2B 0x92 0x54 0x7C 0x80 */
   static const uint8_t p_l1t1[] = { 0x00u, 0x00u, 0x00u, 0x01u, 0x61u, 0xE0u, 0x2Bu, 0x92u, 0x54u, 0x7Cu, 0x80u };
   /* 同上但 adaptive=0：11100000 00101011 10010000 10000000 -> 0xE0 0x2B 0x90 0x80 */
   static const uint8_t p_no_mmco[] = { 0x00u, 0x00u, 0x00u, 0x01u, 0x61u, 0xE0u, 0x2Bu, 0x90u, 0x80u };
   unsigned dpb = 0u, ltr = 0u;
   char why[160];
   int ok = 1;

   out[0] = '\0';
   d12v_pure_h264_ltr_caps(1, 1, &dpb, &ltr);
   if (dpb != 2u || ltr != 1u) {
      ok = 0;
      d12v_pure_put(out, n, "h264/on got %u/%u want 2/1; ", dpb, ltr);
   }
   d12v_pure_h264_ltr_caps(1, 0, &dpb, &ltr);
   if (dpb != 1u || ltr != 0u) {
      ok = 0;
      d12v_pure_put(out, n, "h264/off got %u/%u want 1/0; ", dpb, ltr);
   }
   d12v_pure_h264_ltr_caps(1, D12V_EXPECT_NONE, &dpb, &ltr);
   if (dpb != 2u || ltr != 1u) {
      ok = 0;
      d12v_pure_put(out, n, "h264/none got %u/%u want 2/1; ", dpb, ltr);
   }
   d12v_pure_h264_ltr_caps(0, 1, &dpb, &ltr);
   if (dpb != 1u || ltr != 0u) {
      ok = 0;
      d12v_pure_put(out, n, "hevc/on got %u/%u want 1/0; ", dpb, ltr);
   }
   why[0] = '\0';
   if (!d12v_pure_h264_check_ltr_slice(idr_ltr, sizeof(idr_ltr), 4u, 2u, 5u, 1, -1, 0, why, sizeof(why))) {
      ok = 0;
      d12v_pure_put(out, n, "idr_ltr rejected (%s); ", why);
   }
   if (d12v_pure_h264_check_ltr_slice(idr_no_ltr, sizeof(idr_no_ltr), 4u, 2u, 5u, 1, -1, 0, why, sizeof(why))) {
      ok = 0;
      d12v_pure_put(out, n, "idr_no_ltr unexpectedly accepted; ");
   }
   if (!d12v_pure_h264_check_ltr_slice(p_l1t1, sizeof(p_l1t1), 4u, 2u, 5u, 0, 0, 1, why, sizeof(why))) {
      ok = 0;
      d12v_pure_put(out, n, "p_l1t1 rejected (%s); ", why);
   }
   if (d12v_pure_h264_check_ltr_slice(p_no_mmco, sizeof(p_no_mmco), 4u, 2u, 5u, 0, 0, 1, why, sizeof(why))) {
      ok = 0;
      d12v_pure_put(out, n, "p_no_mmco unexpectedly accepted; ");
   }
   if (ok)
      snprintf(out, n, "caps h264(on=2/1,off=1/0) hevc(on=1/0) slice(idr=ok/rej p=ok/rej)");
   return ok;
}

/* 平面 alpha 的混合：k 为 1 覆盖（取这一路）、k 为 0 保留（取背景）两种照旧短路；0.5 在 gamma 2.2 的
 * 线性上按覆盖度加权再加回去（与驱动的 d3d12_video_lut_blend_linear 同一算法）。白块压到半幅、红块压到
 * 半幅两组取值按 255·pow(0.5·pow(v/255,2.2), 1/2.2) 算出：255 → 186，191 → 139（直接减半给 128 与 96，差 58 与 43 个码值）。 */
static int
d12v_vpure_vp_alpha(char *out, size_t n)
{
   static const struct {
      uint32_t src, dst;
      float k;
      uint32_t want;
   } c[] = {
      { 191u, 0u, 1.0f, 191u },
      { 0u, 191u, 1.0f, 0u },
      { 191u, 0u, 0.0f, 0u },
      { 255u, 0u, 0.5f, 186u },
      { 191u, 0u, 0.5f, 139u },
      { 0u, 191u, 0.5f, 139u },
      { 255u, 255u, 0.5f, 255u },
   };
   unsigned bad = 0;
   char first[160] = "";

   out[0] = '\0';
   for (size_t i = 0; i < sizeof(c) / sizeof(c[0]); i++) {
      const uint32_t got = d12v_pure_vp_blend_linear(c[i].src, c[i].dst, c[i].k);

      if (got != c[i].want && bad++ == 0u)
         snprintf(first, sizeof(first), "src=%u dst=%u k=%.2f got=%u want=%u", c[i].src, c[i].dst, (double)c[i].k,
                  got, c[i].want);
      d12v_pure_put(out, n, "%ssrc=%u/dst=%u/k=%.2f=%u", i ? " " : "", c[i].src, c[i].dst, (double)c[i].k, got);
   }
   if (bad != 0u) {
      char tail[1024];

      snprintf(tail, sizeof(tail), "%s", out);
      snprintf(out, n, "%u mismatch(es), first: %s; %s", bad, first, tail);
   }
   return bad == 0u;
}

typedef struct D12V_PURE_ITEM {
   const char *name;
   int (*check)(char *out, size_t n);
} D12V_PURE_ITEM;

static const D12V_PURE_ITEM d12v_pure_items[] = {
   { "vpure_own_adapter", d12v_vpure_own_adapter },
   { "vpure_expect", d12v_vpure_expect },
   { "vpure_vp_alpha", d12v_vpure_vp_alpha },
   { "vpure_luid", d12v_vpure_luid },
   { "vpure_decode_plan", d12v_vpure_decode_plan },
   { "vpure_vcaps_seen", d12v_vpure_vcaps_seen },
   { "vpure_level", d12v_vpure_level },
   { "vpure_encode_caps", d12v_vpure_encode_caps },
   { "vpure_h264_ltr", d12v_vpure_h264_ltr },
   { "vpure_subresource", d12v_vpure_subresource },
   { "vpure_crc_layout", d12v_vpure_crc_layout },
   { "vpure_h264_plan", d12v_vpure_h264_plan },
   { "vpure_psnr_floor", d12v_vpure_psnr_floor },
   { "vpure_cbr_window", d12v_vpure_cbr_window },
   { "vpure_headers", d12v_vpure_headers },
   { "vpure_metadata", d12v_vpure_metadata },
   { "vpure_vp_reference", d12v_vpure_vp_reference },
   { "vpure_stats_layout", d12v_vpure_stats_layout },
   { "vpure_h264_bad", d12v_vpure_h264_bad },
   { "vpure_ts_window", d12v_vpure_ts_window },
   { "vpure_arch_iocoherent", d12v_vpure_arch_iocoherent },
   { "vpure_vconf_readback", d12v_vpure_vconf_readback },
   { "vpure_vconf_guard", d12v_vpure_vconf_guard },
   { "vpure_vconf_profile", d12v_vpure_vconf_profile },
};

#endif /* D3D12PROBE_VPURE_H */
