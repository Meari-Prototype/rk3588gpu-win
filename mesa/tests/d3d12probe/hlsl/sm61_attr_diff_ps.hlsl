// -sm6 的 sm61_attr_diff_ps：用透视重心坐标与三个顶点上的浮点属性重建插值结果，
// 与硬件普通插值出的同一个属性相减，取绝对值乘 20 写进 8 位 UNORM 输出：重建正确
// 时差小于 1/(2*255*20)，量化后为 0。输入签名与顶点段同一组，按顶点项在寄存器 2。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
struct VSOut {
   nointerpolation uint4 a : ATTRV;
   float av : ATTRP;
   nointerpolation float av2 : ATTRF;
   float4 pos : SV_Position;
};

float4 main(VSOut v, float3 bary : SV_Barycentrics) : SV_Target
{
   const float3 at = float3(GetAttributeAtVertex(v.av2, 0u), GetAttributeAtVertex(v.av2, 1u),
                            GetAttributeAtVertex(v.av2, 2u));

   return float4(abs(dot(bary, at) - v.av) * 20.0f, 0.0f, 0.0f, 0.0f);
}
