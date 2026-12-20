// -sm6 的 sm61_bary_vs：三角形列表的三个顶点，屏幕坐标 (0,0)、(4,0)、(0,4)，
// 第三分量为 0；第二个顶点的 w 取 4，另两个取 1，使透视插值与非透视插值的重心不同。
// 屏幕坐标换裁剪坐标：x_ndc = x / 2 - 1，y_ndc = 1 - y / 2，裁剪坐标是 ndc 乘 w。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
float4 main(uint vid : SV_VertexID) : SV_Position
{
   if (vid == 0u)
      return float4(-1.0f, 1.0f, 0.0f, 1.0f);
   if (vid == 1u)
      return float4(4.0f, 4.0f, 0.0f, 4.0f);
   return float4(-1.0f, -1.0f, 0.0f, 1.0f);
}
