// 计算着色器：把一个 DRAW 参数写进 u0 的第 0 条命令。
// 四个根常量依次是顶点数、实例数、首顶点、首实例，与 D3D12_DRAW_ARGUMENTS 的四个字段
// 同序、同为 4 字节。只用一个线程：参数缓冲里只有这一条命令。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
RWByteAddressBuffer u : register(u0, space0);
cbuffer Args : register(b0, space0)
{
   uint4 args;
};

[numthreads(1, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
   u.Store4(0, args);
}
