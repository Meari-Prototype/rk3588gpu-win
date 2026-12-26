// rk_yuv420_vectors.h：NV12、P010 共享表面两平面布局的共享向量表——主机单测 test/core/test_mem.c 的 TestSurfdesc 与
//   mesa vcore 的 VideoFormat_test.cpp（test_shared_nv12_layout_matches_kernel）共同包含，两端各按自己的实现
//   （内核 surfdesc.h 的 RkgSurfYuvLayout、用户态 VideoFormatLayout.h 的 vfmtComputeLayout）逐行核对。改一端的公式，
//   两端的单测都会失败。不进内核与任何产品库。
// 文档：KMD-MEM-ALLOC、VID-D11V-FMT
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include "rk_yuv420_layout.h"   // 定宽整数

// 一行一个共享表面：Fmt 是 DXGI_FORMAT 原值（103 = NV12、104 = P010），W × H 是像素，Bind 是 RKG_SURF_PRIV.BindFlags，
// Pitch 是 D3D 用户态驱动建资源时写进 RKG_SURF_PRIV.Pitch 的行距（align(宽 × 每样本字节, 256)，契约头的
// RKG_SURF_PITCH_ALIGN）。AlignedH、Chroma、Compact、Total 是两端都要算出的对齐高度、色度起点、紧凑行距与总长；Alloc 等于
// 用户态按 4 KiB 取整后的层大小（内核按它当分配大小核）。带 BIND_DECODER 的 P010 含紧凑区（紧凑行距
// align(ceil(宽 × 10 / 8), 256)，长 = 紧凑行距 × 对齐高 × 3 / 2）。开发板上还没有记下 NV12 与 P010 的 RKG_SURF_PRIV
// 原值（那条日志只有原因串），BindFlags 另按 SDK 把 0 与全 1 各输入一遍。
// 只用 C 与 C++ 都收的写法：位置初始化，不用指定初始化与位域。
typedef struct _RKG_YUV420_VECTOR {
  uint32_t Fmt, W, H, Bind, Pitch, AlignedH;
  uint64_t Chroma, Compact, Total, Alloc;
} RKG_YUV420_VECTOR;

static const RKG_YUV420_VECTOR RkgYuv420Vectors[] = {
  { 103u, 1920u, 1080u, 0x28u,  2048u, 1080u, 2211840ull, 0u, 3317760ull, 3317760ull },     // 浏览器共享的视频帧（着色器资源 + 渲染目标）
  { 103u, 1920u, 1080u, 0x208u, 2048u, 1088u, 2228224ull, 0u, 3342336ull, 3342336ull },     // 带 BIND_DECODER 的解码表面
  { 103u, 1280u, 720u,  0x28u,  1280u, 720u,  921600ull,  0u, 1382400ull, 1384448ull },
  { 103u, 3840u, 2160u, 0x200u, 3840u, 2176u, 8355840ull, 0u, 12533760ull, 12533760ull },
  { 103u, 64u,   64u,   0u,     256u,  64u,   16384ull,   0u, 24576ull,   24576ull },
  { 103u, 352u,  288u,  0x200u, 512u,  320u,  163840ull,  0u, 245760ull,  245760ull },
  { 103u, 640u,  360u,  0xFFFFFFFFu, 768u, 384u, 294912ull, 0u, 442368ull, 442368ull },    // BindFlags 全 1：含 BIND_DECODER
  { 104u, 1920u, 1080u, 0x28u,  3840u, 1080u, 4147200ull, 0u,    6220800ull,  6221824ull },  // 10 位视频帧（无紧凑区）
  { 104u, 1920u, 1080u, 0x208u, 3840u, 1088u, 4177920ull, 2560u, 10444800ull, 10444800ull }, // HEVC Main10 / AV1 10 位解码表面
  { 104u, 1280u, 720u,  0x28u,  2560u, 720u,  1843200ull, 0u,    2764800ull,  2764800ull },
  { 104u, 3840u, 2160u, 0x200u, 7680u, 2176u, 16711680ull, 4864u, 40943616ull, 40943616ull },
  { 104u, 64u,   64u,   0u,     256u,  64u,   16384ull,   0u,    24576ull,    24576ull },
  { 104u, 352u,  288u,  0x200u, 768u,  320u,  245760ull,  512u,  614400ull,   614400ull },
  { 104u, 640u,  360u,  0xFFFFFFFFu, 1280u, 384u, 491520ull, 1024u, 1327104ull, 1327104ull }, // BindFlags 全 1：含 BIND_DECODER
};

#define RKG_YUV420_VECTOR_COUNT (sizeof(RkgYuv420Vectors) / sizeof(RkgYuv420Vectors[0]))
