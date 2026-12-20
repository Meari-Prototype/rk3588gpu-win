// -sm6 的 sm6_wavesize16：[WaveSize(16)] 要求每个波 16 条线程。每个线程写回自己的波宽
// 与波内下标，探针按 16 与线程下标模 16 对照。工作组 64×1×1，派发一组。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
RWByteAddressBuffer u : register(u0, space0);

[WaveSize(16)]
[numthreads(64, 1, 1)]
void main(uint3 id : SV_GroupThreadID)
{
   u.Store(id.x * 4u, (WaveGetLaneCount() << 16) | WaveGetLaneIndex());
}
