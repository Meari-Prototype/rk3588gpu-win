// -gsh 的 gsh_uav 第一项：顶点着色器写 register(u0, space0) 的 RWByteAddressBuffer。
// 写内存的顶点段需要内部设备启用 vertexPipelineStoresAndAtomics；
// 未启用时管线创建回 E_NOTIMPL。根签名给顶点可见一张 UAV 表。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
RWByteAddressBuffer outbuf : register(u0, space0);

float4 main() : SV_Position
{
   outbuf.Store(0, 0x12345678u);
   return float4(0.0f, 0.0f, 0.0f, 1.0f);
}
