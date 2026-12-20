// -sm6 的 sm6_dot4add：dot4add_u8packed 把两个打包值的四个字节逐个相乘求和，再加到
// 累加值上。第一项的四个字节都是线程下标 + 1，第二项固定为 2、3、4、5，累加值取 3×下标。
// 工作组 64×1×1，派发一组。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
RWByteAddressBuffer u : register(u0, space0);

[numthreads(64, 1, 1)]
void main(uint3 id : SV_GroupThreadID)
{
   uint a = (id.x + 1u) * 0x01010101u;
   uint r = dot4add_u8packed(a, 0x05040302u, id.x * 3u);

   u.Store(id.x * 4u, r);
}
