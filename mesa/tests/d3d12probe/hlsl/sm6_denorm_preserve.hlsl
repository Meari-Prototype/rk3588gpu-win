// -sm6 的 sm6_denorm_preserve：按 -denorm preserve 编译，FP32 的反规格化数保留。
// 双字 0 与 1 按 FP32 相乘，双字 2 与 3 的低 16 位按 FP16 相乘，结果写到双字 4 与 5。
// 输入由探针在派发前写入原始 UAV，编译期折不掉。工作组 1×1×1，派发一组。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
RWByteAddressBuffer u : register(u0, space0);

[numthreads(1, 1, 1)]
void main()
{
   float16_t h0 = asfloat16((uint16_t)(u.Load(8) & 0xffffu));
   float16_t h1 = asfloat16((uint16_t)(u.Load(12) & 0xffffu));
   float p = asfloat(u.Load(0)) * asfloat(u.Load(4));
   float16_t hp = h0 * h1;

   u.Store(16, asuint(p));
   u.Store(20, (uint)asuint16(hp));
}
