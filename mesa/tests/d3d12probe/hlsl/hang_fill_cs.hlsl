// 恢复一步用的计算着色器：把 i * 3 + 1 写进 u0 的第 i 个元素，共 1024 个 uint。
// 根 UAV 是原始视图（RWByteAddressBuffer），工作组 64 个线程，派发 16 组。
// 期望值由探针在 C 里按同一算式算出，读回逐元素比对。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PCS
//
RWByteAddressBuffer u : register(u0);

[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
   u.Store(id.x * 4u, id.x * 3u + 1u);
}
