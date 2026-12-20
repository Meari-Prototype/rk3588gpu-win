// -sm6 的 sm6_wave_match：WaveMatch 把同一波内值相同的线程编成一组，返回 128 位掩码。
// 值取线程下标的最低位，掩码因此在奇偶两组之间交替；四个双字按线程下标写回原始 UAV。
// 工作组 64×1×1，派发一组，探针按设备报的波宽算期望。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
RWByteAddressBuffer u : register(u0, space0);

[numthreads(64, 1, 1)]
void main(uint3 id : SV_GroupThreadID)
{
   uint4 mask = WaveMatch(id.x & 1u);

   u.Store(id.x * 16u + 0u, mask.x);
   u.Store(id.x * 16u + 4u, mask.y);
   u.Store(id.x * 16u + 8u, mask.z);
   u.Store(id.x * 16u + 12u, mask.w);
}
