// 顶点着色器：没有顶点缓冲，按 SV_VertexID 输出一个盖满视口的大三角形。
// 逻辑运算的绘制用它把像素着色器的常量写满整张 16x16 的渲染目标。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
float4 main(uint id : SV_VertexID) : SV_Position
{
   // 三个顶点在裁剪空间里包住 [-1,1] 的正方形
   const float2 p = id == 0u ? float2(-1.0f, -1.0f)
                  : id == 1u ? float2(3.0f, -1.0f)
                             : float2(-1.0f, 3.0f);
   return float4(p, 0.0f, 1.0f);
}
