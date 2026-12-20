// fxc: /T ps_5_0 /E main
// 像素阶段读原始与结构化 UAV：ld_raw、ld_structured 与两种 bufinfo。
// 像素阶段的 u# 与输出寄存器同名空间，u0 撞 o0，所以从 u1 起。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
RWByteAddressBuffer raw : register(u1);
RWStructuredBuffer<float4> sbuf : register(u2);
float4 main(float4 p : SV_Position) : SV_Target
{
    uint raw_bytes;
    raw.GetDimensions(raw_bytes);
    uint count, stride;
    sbuf.GetDimensions(count, stride);
    uint v = raw.Load(4);
    return sbuf[1] + float4(v, raw_bytes, count + stride, 1);
}
