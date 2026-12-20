// -gsh 的 DXBC 子测试用的计算段（cs_5_1）：与 cs_5_0 同形，资源声明在资源
// 空间 1（space1）。根签名的 UAV 表要写 RegisterSpace=1 才能对上：D3D12
// 运行时按空间与寄存器把描述符表接到着色器的资源声明。工作组 1x1x1。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
RWByteAddressBuffer outbuf : register(u0, space1);

[numthreads(1, 1, 1)]
void main()
{
   for (uint i = 0u; i < 4u; ++i)
      outbuf.Store(i * 4u, 0x2000u + i);
}
