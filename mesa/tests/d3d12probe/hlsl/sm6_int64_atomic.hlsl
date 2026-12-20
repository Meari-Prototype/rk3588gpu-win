// -sm6 的 sm6_int64_atomic：原始 UAV 上的 64 位整数原子。双字 0 上的 64 位值加 1，
// 双字 2 起的 64 位值加线程下标 + 1，0 号线程对双字 4 起的值做一次比较交换。
// 派发前缓冲已清零。工作组 64×1×1，派发一组。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
RWByteAddressBuffer u : register(u0, space0);

[numthreads(64, 1, 1)]
void main(uint3 id : SV_GroupThreadID)
{
   uint64_t orig;

   u.InterlockedAdd64(0u, (uint64_t)1u, orig);
   u.InterlockedAdd64(8u, (uint64_t)(id.x + 1u), orig);
   if (id.x == 0u)
      u.InterlockedCompareExchange64(16u, (uint64_t)0u,
                                     ((uint64_t)0x11223344u << 32) | (uint64_t)0x55667788u, orig);
}
