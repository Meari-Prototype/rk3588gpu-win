// -sm6 的 sm66_pack：打包与解包的六个函数各算一次，单线程写十二个双字。
// 前四个双字依次是 pack_u8、pack_s8、pack_clamp_u8、pack_clamp_s8 的返回值；
// 其后四个是 unpack_u8u32 的四个分量，最后四个是 unpack_s8s32 的四个分量
// （符号扩展后的值按无符号存）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
RWByteAddressBuffer u : register(u0, space0);

[numthreads(1, 1, 1)]
void main()
{
   u.Store(0u, pack_u8(uint4(0x112u, 0x34u, 0x56u, 0x178u)));
   u.Store(4u, pack_s8(int4(-1, 2, -128, 127)));
   u.Store(8u, pack_clamp_u8(int4(-200, -1, 100, 300)));
   u.Store(12u, pack_clamp_s8(int4(-200, -1, 100, 300)));

   uint4 a = unpack_u8u32(0x7f64ff80u);
   u.Store(16u, a.x);
   u.Store(20u, a.y);
   u.Store(24u, a.z);
   u.Store(28u, a.w);

   int4 b = unpack_s8s32(0x7f64ff80u);
   u.Store(32u, (uint)b.x);
   u.Store(36u, (uint)b.y);
   u.Store(40u, (uint)b.z);
   u.Store(44u, (uint)b.w);
}
