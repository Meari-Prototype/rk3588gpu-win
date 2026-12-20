// 用途：按 SV_VertexID 输出覆盖整张渲染目标的两个三角形（六个顶点），供 -sfb 的
// sfb_write_ps 用；没有顶点缓冲，也没有输入布局。
// 约束：只画离屏纹理，不开窗口、不画到屏幕。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//

struct VSOut
{
   float4 pos : SV_Position;
};

VSOut main(uint vid : SV_VertexID)
{
   static const float2 corners[6] = {
      float2(-1.0, -1.0), float2(1.0, -1.0), float2(-1.0, 1.0),
      float2(-1.0, 1.0), float2(1.0, -1.0), float2(1.0, 1.0),
   };
   VSOut o;

   o.pos = float4(corners[vid], 0.0, 1.0);
   return o;
}
