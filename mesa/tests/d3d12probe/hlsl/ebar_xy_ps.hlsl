// 像素着色器：按像素坐标输出颜色。SV_Position 给的是像素中心，取整之后是列与行。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
uint2 main(float4 pos : SV_Position) : SV_Target
{
   return uint2((uint)pos.x, (uint)pos.y);
}
