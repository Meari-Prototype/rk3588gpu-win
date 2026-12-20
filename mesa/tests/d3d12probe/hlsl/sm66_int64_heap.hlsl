// -sm6 的 sm66_int64_heap：描述符表里的 RWByteAddressBuffer（不是根描述符）上
// 的 64 位整数原子。每个线程对偏移 0 加 (1 << 32) + 线程下标，再对偏移 8 取
// 线程下标左移 40 位后的最大值。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
RWByteAddressBuffer u : register(u0, space0);

[numthreads(64, 1, 1)]
void main(uint3 id : SV_GroupThreadID)
{
   uint64_t orig;

   u.InterlockedAdd64(0u, (1ull << 32) + (uint64_t)id.x, orig);
   u.InterlockedMax64(8u, ((uint64_t)id.x) << 40, orig);
}
