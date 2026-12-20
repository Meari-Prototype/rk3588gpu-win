// -sm6 的 sm67_quad_vote：QuadAny 与 QuadAll 在四元组内的取值。线程下标取自
// SV_DispatchThreadID，一组 64 个线程。每个线程写四个双字：condA = (gi % 5 == 0)
// 的 QuadAny 与 QuadAll，condB = (gi < 32) 的 QuadAny 与 QuadAll，取值 0 或 1。
// 探针按线程下标把这四列拼成四个 64 位掩码，与按公式算出的掩码比对。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
RWByteAddressBuffer u : register(u0, space0);

[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
   const uint gi = id.x;
   const bool condA = (gi % 5u) == 0u;
   const bool condB = gi < 32u;
   const uint o = gi * 16u;

   u.Store(o + 0u, QuadAny(condA) ? 1u : 0u);
   u.Store(o + 4u, QuadAll(condA) ? 1u : 0u);
   u.Store(o + 8u, QuadAny(condB) ? 1u : 0u);
   u.Store(o + 12u, QuadAll(condB) ? 1u : 0u);
}
