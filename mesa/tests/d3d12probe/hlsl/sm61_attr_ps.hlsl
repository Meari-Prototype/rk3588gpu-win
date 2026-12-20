// -sm6 的 sm61_attr_ps：按顶点读三个顶点上的 uint4，再按平直插值读同一个属性。
// 前三个通道是 GetAttributeAtVertex(a, 0～2).x，第四个是 a.x（平直插值取的是首顶点
// 的值）。输入签名取与顶点段同一组的成员，使 0x100 那一项的寄存器与顶点段一致。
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

uint4 main(VSOut v, float3 bary : SV_Barycentrics) : SV_Target
{
   (void)bary;
   return uint4(GetAttributeAtVertex(v.a, 0u).x, GetAttributeAtVertex(v.a, 1u).x,
                GetAttributeAtVertex(v.a, 2u).x, v.a.x);
}
