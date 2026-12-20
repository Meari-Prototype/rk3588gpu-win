// 顶点着色器（vs_6_0）：四边形与等值线补丁的控制点。按 SV_VertexID 输出 NDC 四角的
// 四个控制点（0 左上、1 右上、2 左下、3 右下），四边形补丁四个都用；等值线补丁是两个
// 控制点的补丁，只用前两个，域段不读控制点的位置。控制点在 NDC 四角时，四边形域的
// 域点 (u,v) 经双线性插值落在连续像素 ((x+0.5)/64, (y+0.5)/64) 上。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
static const float2 corners[4] = {
   { -1.0f, 1.0f },
   { 1.0f, 1.0f },
   { -1.0f, -1.0f },
   { 1.0f, -1.0f },
};

float4 main(uint id : SV_VertexID) : POSITION
{
   const float2 c = corners[id % 4u];

   return float4(c.x, c.y, 0.0f, 1.0f);
}
