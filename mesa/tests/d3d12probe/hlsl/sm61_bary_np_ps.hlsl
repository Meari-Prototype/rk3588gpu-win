// -sm6 的 sm61_bary_np_ps：按非透视（屏幕空间线性）插值读重心坐标，写成四个
// 32 位无符号整数，第四个分量填 0。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
uint4 main(noperspective float3 bary : SV_Barycentrics) : SV_Target
{
   return asuint(float4(bary, 0.0f));
}
