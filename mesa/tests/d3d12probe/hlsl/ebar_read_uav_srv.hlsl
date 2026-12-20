// 计算着色器：把 t0 的第 i 个元素乘 2 写进 u0 的第 i 个元素。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
Buffer<uint> in_buf : register(t0);
RWBuffer<uint> out_buf : register(u0);

[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
   out_buf[id.x] = in_buf[id.x] * 2u;
}
