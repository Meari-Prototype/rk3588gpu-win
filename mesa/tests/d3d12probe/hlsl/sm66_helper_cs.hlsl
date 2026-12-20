// -sm6 的 sm66_helper_cs：计算着色器里没有辅助线程，IsHelperLane() 对每个线程
// 都应为假。每个线程写一个双字：是辅助线程写 1，否则写 0。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
RWByteAddressBuffer u : register(u0, space0);

[numthreads(64, 1, 1)]
void main(uint3 id : SV_GroupThreadID)
{
   u.Store(id.x * 4u, IsHelperLane() ? 1u : 0u);
}
