// 计算着色器：把 i * 3 + 1 写进 u0 的第 i 个元素。缓冲区 1024 个 uint，工作组 64 个线程。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
RWBuffer<uint> out_buf : register(u0);

[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
   out_buf[id.x] = id.x * 3u + 1u;
}
