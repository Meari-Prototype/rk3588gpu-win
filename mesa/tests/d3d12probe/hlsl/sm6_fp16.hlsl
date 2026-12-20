// -sm6 的 sm6_fp16：native 16 位类型的乘与减。低 16 位是整数 2×下标+1 的 FP16 位模式，
// 高 16 位是 1.0+2^-12 在 FP16 里舍入的结果（1.0；FP32 能表示 1.000244140625）。
// 工作组 64×1×1，派发一组。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
RWByteAddressBuffer u : register(u0, space0);

[numthreads(64, 1, 1)]
void main(uint3 id : SV_GroupThreadID)
{
   float16_t a = (float16_t)(id.x + 1u) * (float16_t)2.0 - (float16_t)1.0;
   float16_t b = (float16_t)1.0 + (float16_t)0.000244140625; /* 2^-12 */

   u.Store(id.x * 4u, (uint)asuint16(a) | ((uint)asuint16(b) << 16));
}
