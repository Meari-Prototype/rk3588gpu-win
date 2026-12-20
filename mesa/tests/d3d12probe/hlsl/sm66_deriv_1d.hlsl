// -sm6 的 sm66_deriv_1d：一维四元组（四个连续通道）里 f = 线程下标平方 的导数。
// 每个线程按细 x、细 y、粗 x、粗 y 的次序写四个单精度浮点数。细导数由四元组里
// 同一行（列）相邻通道的差分算出；粗导数在四元组内取同一个值，取哪一行（列）
// 由实现决定，探针只核对它与本四元组某个细导数相等。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
RWByteAddressBuffer u : register(u0, space0);

[numthreads(64, 1, 1)]
void main(uint3 id : SV_GroupThreadID)
{
   float f = (float)(id.x * id.x);

   u.Store(id.x * 16u + 0u, asuint(ddx_fine(f)));
   u.Store(id.x * 16u + 4u, asuint(ddy_fine(f)));
   u.Store(id.x * 16u + 8u, asuint(ddx_coarse(f)));
   u.Store(id.x * 16u + 12u, asuint(ddy_coarse(f)));
}
