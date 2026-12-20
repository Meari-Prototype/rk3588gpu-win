// -sm6 的 sm66_typed_i64_cmpxchg：类型化纹理（RWTexture2D<uint64_t>，格式 R32G32_UINT，
// 4x4）上的 64 位比较交换。工作组 16×1×1，派发 1 组，线程 t 只访问纹素 t（坐标 (t % 4, t / 4)）。
// 探针上传的初值是 v0 = (t << 32) | 0xFFFFFFF0。偶数线程的比较值取 v0，交换成功；奇数线程
// 取 v0 + 1，交换失败、纹素保持原值。交换值是 0xC0DE000000000000 | t。
// 返回的原值写进 u1（RWByteAddressBuffer）的第 t 个 64 位，低 32 位在前。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
RWTexture2D<uint64_t> tex : register(u0, space0);
RWByteAddressBuffer out_buf : register(u1, space0);

[numthreads(16, 1, 1)]
void main(uint3 id : SV_GroupThreadID)
{
   const uint t = id.x;
   const uint2 xy = uint2(t % 4u, t / 4u);
   const uint64_t v0 = ((uint64_t)t << 32) | 0xFFFFFFF0ull;
   const uint64_t compare = ((t & 1u) == 0u) ? v0 : v0 + 1ull;
   const uint64_t value = 0xC0DE000000000000ull | (uint64_t)t;
   uint64_t orig;

   InterlockedCompareExchange(tex[xy], compare, value, orig);
   out_buf.Store2(t * 8u, uint2((uint)orig, (uint)(orig >> 32)));
}
