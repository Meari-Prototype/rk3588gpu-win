// -gsh 的 DXBC 子测试用的计算段（cs_5_0）：往原始 UAV 写四个递增值，派发后
// 经回读堆读回比对。资源在缺省资源空间（space0）的 u0。工作组 1x1x1。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
RWByteAddressBuffer outbuf : register(u0);

[numthreads(1, 1, 1)]
void main()
{
   for (uint i = 0u; i < 4u; ++i)
      outbuf.Store(i * 4u, 0x1000u + i);
}
