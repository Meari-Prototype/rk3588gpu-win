// 计算着色器：把一条 DRAW 命令的参数写进 u0 指向的缓冲，供之后的 ExecuteIndirect 读。
// 前 8 字节是两个根常量（根签名的两个双字），其后 16 字节是 D3D12_DRAW_ARGUMENTS 的
// 四个字段（顶点数、实例数、首顶点、首实例），与命令签名的步长 24 一致。
// 两组绘制字段拆成两个 uint2：uint4 在常量缓冲里按 16 字节对齐，会与
// D3D12_DRAW_ARGUMENTS 的紧密排布错开。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
RWByteAddressBuffer args : register(u0, space0);
cbuffer Params : register(b0, space0)
{
   float2 disp;
   uint2 draw0;
   uint2 draw1;
};

[numthreads(1, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
   args.Store2(0, asuint(disp));
   args.Store2(8, draw0);
   args.Store2(16, draw1);
}
