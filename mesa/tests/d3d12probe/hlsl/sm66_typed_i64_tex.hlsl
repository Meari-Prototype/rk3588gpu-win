// -sm6 的 sm66_typed_i64_tex：类型化纹理（RWTexture2D<uint64_t>，资源与视图的格式是
// R32G32_UINT，4x4）上的 64 位整数原子。工作组 16×1×1，派发 4 组，线程号 t = 0..63。
// 目标纹素的下标 i = t % 16，坐标 (i % 4, i / 4)；按行号 i / 4 选运算：
//   0 行：InterlockedAdd，加 0x0000000100000001 * (t + 1)；
//   1 行：InterlockedMax，取 (t << 40) | t；
//   2 行：InterlockedOr，或 1 << t；
//   3 行：InterlockedXor，异或 t * 0x9E3779B97F4A7C15（按 2^64 回绕）。
// 四种运算都可交换，结果与线程的执行次序无关。初值由探针上传：
// 纹素 i 是 (i << 32) | 0xFFFFFFF0，0 行的加法因此在低 32 位上进位到高 32 位。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
RWTexture2D<uint64_t> tex : register(u0, space0);

[numthreads(16, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
   const uint t = id.x;
   const uint i = t % 16u;
   const uint row = i / 4u;
   const uint2 xy = uint2(i % 4u, i / 4u);
   const uint64_t t64 = (uint64_t)t;

   if (row == 0u)
      InterlockedAdd(tex[xy], 0x0000000100000001ull * (t64 + 1ull));
   else if (row == 1u)
      InterlockedMax(tex[xy], (t64 << 40) | t64);
   else if (row == 2u)
      InterlockedOr(tex[xy], 1ull << t64);
   else
      InterlockedXor(tex[xy], t64 * 0x9E3779B97F4A7C15ull);
}
