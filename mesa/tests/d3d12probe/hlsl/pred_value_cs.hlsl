// 计算着色器：把一个 64 位谓词值写进 u0 的第 0 个 8 字节。-pred 组的 pred_uav 用它把
// 谓词写进 UAV，再由 UAV 屏障与状态转换交给 SetPredication 读。
// 两个根常量依次是低 32 位与高 32 位，避免要求 shaderInt64。
// 用原始视图：根描述符里没有格式，类型化的缓冲视图只能放在描述符表里（与 qry_stats_cs 相同）。
// 一个线程，只写第 0 个 8 字节。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
RWByteAddressBuffer u : register(u0, space0);
cbuffer Value : register(b0, space0)
{
   uint2 v;
};

[numthreads(1, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
   u.Store2(0, v);
}
