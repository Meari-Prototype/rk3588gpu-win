// -sm6 的 sm69_isspecial_f16：每个线程读一个 16 位输入，把 isnan、isinf、isfinite、
// isnormal 四位写成一个 uint。输入按下面的常量表给出，包含零、非规格化数、规格化数、
// 无穷与两种 NaN。工作组 16×1×1，多出的四个线程读零。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
RWByteAddressBuffer o : register(u0, space0);
ByteAddressBuffer i : register(t0, space0);

[numthreads(16, 1, 1)]
void main(uint3 id : SV_GroupThreadID)
{
   half h = i.Load<half>(id.x * 2u);
   uint r = (isnan(h) ? 1u : 0u) | (isinf(h) ? 2u : 0u) | (isfinite(h) ? 4u : 0u) |
            (isnormal(h) ? 8u : 0u);

   o.Store(id.x * 4u, r);
}
