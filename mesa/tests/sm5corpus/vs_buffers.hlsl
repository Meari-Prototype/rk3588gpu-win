// fxc: /T vs_5_0 /E main
// 顶点阶段读 StructuredBuffer 与 ByteAddressBuffer：ld_structured、ld_raw。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
StructuredBuffer<float4> sbuf : register(t0);
ByteAddressBuffer raw : register(t1);
float4 main(uint id : SV_VertexID) : SV_Position
{
    float4 a = sbuf[id];
    uint n = raw.Load(id * 4);
    return a + float4(n, n, n, 0);
}
