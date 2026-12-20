// 计算着色器：把 u0 的每个元素加 1。第二次派发读上一次派发写进同一个 UAV 的结果。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
RWBuffer<uint> buf : register(u0);

[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
   buf[id.x] = buf[id.x] + 1u;
}
