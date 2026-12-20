// -sm6 的 sm6_wave_multiprefix：WaveMultiPrefixSum 在 WaveMatch 分出的组内做前缀和，
// 只累加同组中排在当前线程之前的线程，不含自己。值取线程下标，结果按线程下标写回。
// 工作组 64×1×1，派发一组。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
RWByteAddressBuffer u : register(u0, space0);

[numthreads(64, 1, 1)]
void main(uint3 id : SV_GroupThreadID)
{
   uint4 mask = WaveMatch(id.x & 1u);
   uint sum = WaveMultiPrefixSum(id.x, mask);

   u.Store(id.x * 4u, sum);
}
