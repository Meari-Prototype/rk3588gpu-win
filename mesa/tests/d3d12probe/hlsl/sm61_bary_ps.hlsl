// -sm6 的 sm61_bary_ps：按透视插值读重心坐标，写成四个 32 位无符号整数，
// 第四个分量填 0。判定只看三个分量的大小次序与读数，不看位模式是否与期望逐位相同。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
uint4 main(float3 bary : SV_Barycentrics) : SV_Target
{
   return asuint(float4(bary, 0.0f));
}
