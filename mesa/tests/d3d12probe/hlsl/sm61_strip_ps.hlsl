// -sm6 的 sm61_strip_ps：三角形带上按顶点读顶点号，前三个通道是三个顶点的号，
// 第四个填 0。第一个三角形的顶点次序是 (0,1,2)，第二个是 (1,3,2)。输入签名与顶点段
// 同一组，顶点号的寄存器一致。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
struct VSOut {
   nointerpolation uint id : ATTRID;
   float4 pos : SV_Position;
};

uint4 main(VSOut v) : SV_Target
{
   return uint4(GetAttributeAtVertex(v.id, 0u), GetAttributeAtVertex(v.id, 1u),
                GetAttributeAtVertex(v.id, 2u), 0u);
}
