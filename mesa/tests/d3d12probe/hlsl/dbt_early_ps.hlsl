// -dbt 的 dbt_early：强制提前深度、范围测试与深度写，在像素段给原始 UAV 计数器加一。
// 颜色与计数器只用于观察测试次序，不改变其它子测试的绿色判定。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
RWByteAddressBuffer counter : register(u0);

[earlydepthstencil]
float4 main() : SV_Target
{
   counter.InterlockedAdd(0u, 1u);
   return float4(0.0f, 1.0f, 0.0f, 1.0f);
}
