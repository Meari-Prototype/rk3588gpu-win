// -sm6 的 sm61_attr_vs：与 sm61_bary_vs 同一个三角形，另给每个顶点三种输出：
// 按顶点读的 uint4（x 是 0x100 + 顶点号）、普通浮点属性与它的第二份（供按顶点读）。
// 语义名不以数字结尾，免被 HLSL 当成同一语义的另一下标；SV_Position 排在最后，
// 使各用户属性的硬件寄存器在顶点段与像素段一致（像素段的签名声明同一组的成员）。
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

VSOut main(uint vid : SV_VertexID)
{
   VSOut o;

   if (vid == 0u)
      o.pos = float4(-1.0f, 1.0f, 0.0f, 1.0f);
   else if (vid == 1u)
      o.pos = float4(4.0f, 4.0f, 0.0f, 4.0f);
   else
      o.pos = float4(-1.0f, -1.0f, 0.0f, 1.0f);
   o.a = uint4(0x100u + vid, 0x100u + vid, 0x100u + vid, 0x100u + vid);
   o.av = (float)(vid + 1u) * 0.25f;
   o.av2 = o.av;
   return o;
}
