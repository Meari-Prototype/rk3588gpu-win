/*
 * gpu-win/mesa/tests/vdecprobe/vdecprobe_test_conf_priv.h：解码探针单测的一致性链包含（av1dec、vp8、jpeg、conffile、confrun、d3d11_conf 的纯逻辑段）
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 从 vdecprobe_test.c 的包含区原样搬出：次序与各段的 PURE 开关不变（说明见下面各段的注释）。经这条链带进
 * AV1、VP8、JPEG 三份向量。只由要用一致性建段、分类或 -via 帧循环的源文件包含（vdecprobe_test_h264dpb.c、vdecprobe_test_vp9.c、vdecprobe_test_av1.c、
 * vdecprobe_test_conf.c、vdecprobe_test_confseq.c、vdecprobe_test_confbuild.c 与 vdecprobe_test_legacy.c），须在 vdecprobe_test_priv.h 之后包含。vdecprobe_conffile.h 的 VP9 建段要
 * vdecprobe_vp9_vectors.h 的类型，原来靠向量头排在这条链之前，现在由本头先包含它。这几份头的纯逻辑段全是
 * static inline，或其中的 static 函数被头内的 inline 函数引用，多个编译单元包含不报未使用函数。
 */

#ifndef VDECPROBE_TEST_CONF_PRIV_H
#define VDECPROBE_TEST_CONF_PRIV_H

#include "vdecprobe_vp9_vectors.h"   /* vdecprobe_conffile.h 的 VP9 建段（VCF_VP9_SEG、VcfBuildVp9）用 VDV_VP9_FRAME */

/* vdecprobe_av1dec.h 的纯逻辑段（VPDA1_SEG、VPDA1_ITEM 与 Vpda1Walk）：下面 conffile.h 的 AV1 建段
   要用这一份。设备段与 vcodec_av1.h 由这个开关排除，测试程序不链寄存器库。
   vdecprobe_conffile.h 的建段、结果分类与两种输出行同样只编纯逻辑段：过库（-scan）的一段要用
   vdecprobe.c 的各组 -dump 取址与写表入口，测试里没有那一份。 */
#define VDECPROBE_AV1DEC_PURE
#include "vdecprobe_av1dec.h"
#undef VDECPROBE_AV1DEC_PURE

/* vdecprobe_vp8.h 的纯逻辑段（VP8 的 Host 解析、I420 的 MD5 与文件一侧的段结构）：设备段与寄存器库由这个
   开关排除。它要在 vdecprobe_conffile.h 之前包含：那一个头的旧格式建段（vdecprobe_conflegacy.h 的
   VclV8Build）用本文件的 Vp8hParse 与 VP8H_FILE_SEG。 */
#define VDECPROBE_VP8_PURE
#include "vdecprobe_vp8.h"
#undef VDECPROBE_VP8_PURE

/* vdecprobe_jpeg.h 的纯逻辑段（JPEG 的 Host 解析、4096 拼图、PSNR，以及文件一侧的帧头概览与能力核对）：
   设备段与寄存器库由这个开关排除。它要在 vdecprobe_conffile.h 之前包含：那一个头的 JPEG 建段
   （VcfBuildJpeg）用本文件的 VpjFrameInfo 与 VpjFileReject。 */
#define VDECPROBE_JPEG_PURE
#include "vdecprobe_jpeg.h"
#undef VDECPROBE_JPEG_PURE

#define VDECPROBE_CONFFILE_PURE
#include "vdecprobe_conffile.h"
#undef VDECPROBE_CONFFILE_PURE
#include "vdecprobe_confrun.h"   /* -via 的共用帧循环：纯逻辑，单测用假后端 */
#define VDECPROBE_D3D11_CONF_PURE
#include "vdecprobe_d3d11_conf.h" /* -via d3d11 后端的纯逻辑段：profile、格式映射与配置选取 */
#undef VDECPROBE_D3D11_CONF_PURE

#endif /* VDECPROBE_TEST_CONF_PRIV_H */
