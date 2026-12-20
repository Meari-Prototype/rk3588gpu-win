// -gsh 的 gsh_uav 第二项：像素着色器写 register(u0, space0) 的 RWTexture2D。
// 片元段写内存照建，不需要另加启用特性；根签名给像素可见一张
// UAV 表。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
RWTexture2D<float4> outtex : register(u0, space0);

float4 main(float4 pos : SV_Position) : SV_Target
{
   outtex[uint2(0, 0)] = pos;
   return float4(0.0f, 0.0f, 0.0f, 1.0f);
}
