// 顶点着色器（vs_6_0）：gts_tess_cull 的 5 个三角补丁的控制点。SV_VertexID 算出
// 补丁号 p = id/3 与控制点号 c = id%3；补丁常量的因子随控制点传给外壳段：attr.x 是
// 第一条边的细分因子（五个补丁依次 0、-1、NaN、4、4），attr.y 是内部因子（前四个 4、
// 第五个 NaN）。前三个补丁的第一条边因子会让补丁被剔除（任一边因子 <= 0 或 NaN，
// 规范 11.7.11.2），后两个画出；第五个补丁的内因子为 NaN 不剔除（内因子按下限钳制，
// 规范 11.7.11.3）。像素不判，五个补丁的小三角形横向错开摆在目标中部。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct VS_OUT
{
   float4 pos : POSITION;
   float2 attr : CULLF;
};

VS_OUT main(uint id : SV_VertexID)
{
   const uint p = id / 3u;
   const float x0 = -1.0f + 0.4f * (float)p;
   static const float2 corner[3] = {
      { 0.0f, 0.0f },
      { 0.3f, 0.0f },
      { 0.15f, 0.9f },
   };
   VS_OUT o;

   o.attr = float2(4.0f, 4.0f);
   if (p == 0u)
      o.attr.x = 0.0f;
   else if (p == 1u)
      o.attr.x = -1.0f;
   else if (p == 2u)
      o.attr.x = asfloat(0x7fc00000u); /* 静默 NaN */
   else if (p == 4u)
      o.attr.y = asfloat(0x7fc00000u); /* 静默 NaN */
   o.pos = float4(x0 + corner[id % 3u].x, -0.5f + corner[id % 3u].y, 0.0f, 1.0f);
   return o;
}
