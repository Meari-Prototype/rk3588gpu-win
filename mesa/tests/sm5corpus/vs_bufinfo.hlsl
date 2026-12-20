// fxc: /T vs_5_0 /E main
// 顶点阶段对原始与结构化 SRV 各取一次尺寸：bufinfo 走缓冲采样视图的 txs。
// 结构化缓冲的元素是 float2，步长 8；原始缓冲按字节返回。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
ByteAddressBuffer raw : register(t0);
StructuredBuffer<float2> sbuf : register(t1);
float4 main(uint id : SV_VertexID) : SV_Position
{
    uint raw_bytes, count, stride;
    raw.GetDimensions(raw_bytes);
    sbuf.GetDimensions(count, stride);
    float x = (float)(raw_bytes + count + stride) * 0.001f;
    return float4(x, (float)id, 0.0f, 1.0f);
}
