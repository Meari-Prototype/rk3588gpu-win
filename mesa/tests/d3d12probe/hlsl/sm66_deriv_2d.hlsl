// -sm6 的 sm66_deriv_2d：二维 2x2 四元组里 f = x*y + x*x 的导数，x、y 取自
// 组内线程坐标。每个线程按细 x、细 y、粗 x、粗 y 的次序写四个单精度浮点数。
// 细导数由四元组里同一行（列）相邻通道的差分算出；粗导数在四元组内取同一个值，
// 取哪一行（列）由实现决定，探针只核对它与本四元组某个细导数相等。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
RWByteAddressBuffer u : register(u0, space0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_GroupThreadID)
{
   float x = (float)id.x;
   float y = (float)id.y;
   float f = x * y + x * x;
   uint o = (id.y * 8u + id.x) * 16u;

   u.Store(o + 0u, asuint(ddx_fine(f)));
   u.Store(o + 4u, asuint(ddy_fine(f)));
   u.Store(o + 8u, asuint(ddx_coarse(f)));
   u.Store(o + 12u, asuint(ddy_coarse(f)));
}
