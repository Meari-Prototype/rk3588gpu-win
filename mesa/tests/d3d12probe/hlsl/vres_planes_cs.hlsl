// -vres 的 vres_planes_cs：从亮度平面与色度平面的 SRV 各 Load 八个固定坐标，按 UNORM 的最大值
// 量化成整数，写进 RWByteAddressBuffer。两个 SRV 都是二维数组视图（三层纹理取第 1 层，单层纹理取
// 第 0 层的整个数组），色度在色度自己的坐标系里取 (x / 2, y / 2)。工作组 1x1x1。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：VID-TEST-D12V
//
// maxv 是 UNORM 的最大值（8 位 255、10 位 65535），由根常量 b0 给：R8_UNORM 与 R16_UNORM 读出的
// 都是 0～1 的浮点数，乘回最大值并四舍五入即纹理里存的整数。色度两个分量各一个双字。
// 八个坐标与 d3d12probe_vres.h 的 d12v_res_points 相同。
Texture2DArray<float> luma : register(t0, space0);
Texture2DArray<float2> chroma : register(t1, space0);
RWByteAddressBuffer outbuf : register(u0, space0);
uint maxv : register(b0);

static const int2 pts[8] = {
   int2(0, 0), int2(3, 1), int2(17, 9), int2(31, 63),
   int2(100, 50), int2(160, 120), int2(255, 127), int2(317, 239),
};

uint Quantize(float v)
{
   return (uint)(v * (float)maxv + 0.5f);
}

[numthreads(1, 1, 1)]
void main()
{
   for (uint i = 0; i < 8u; ++i) {
      const int2 p = pts[i];
      const int2 q = int2(p.x >> 1, p.y >> 1);
      const float2 c = chroma.Load(int4(q.x, q.y, 0, 0));
      outbuf.Store(i * 12u, Quantize(luma.Load(int4(p.x, p.y, 0, 0))));
      outbuf.Store(i * 12u + 4u, Quantize(c.x));
      outbuf.Store(i * 12u + 8u, Quantize(c.y));
   }
}
