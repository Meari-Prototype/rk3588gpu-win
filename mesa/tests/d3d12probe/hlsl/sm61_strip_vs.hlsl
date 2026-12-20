// -sm6 的 sm61_strip_vs：四个顶点的三角形带，屏幕坐标 (0,0)、(0,4)、(4,0)、(4,4)，
// w 全为 1；每个顶点另输出自己的顶点号，供像素段按顶点读。SV_Position 排在最后，
// 顶点号落在寄存器 0，与像素段的签名一致。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
struct VSOut {
   nointerpolation uint id : ATTRID;
   float4 pos : SV_Position;
};

VSOut main(uint vid : SV_VertexID)
{
   VSOut o;

   if (vid == 0u)
      o.pos = float4(-1.0f, 1.0f, 0.0f, 1.0f);
   else if (vid == 1u)
      o.pos = float4(-1.0f, -1.0f, 0.0f, 1.0f);
   else if (vid == 2u)
      o.pos = float4(1.0f, 1.0f, 0.0f, 1.0f);
   else
      o.pos = float4(1.0f, -1.0f, 0.0f, 1.0f);
   o.id = vid;
   return o;
}
