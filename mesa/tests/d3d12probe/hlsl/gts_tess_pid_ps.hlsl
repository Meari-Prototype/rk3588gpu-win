// 像素着色器（ps_6_0）：按细分之后的图元号取红色分量。补丁拓扑时 SV_PrimitiveID
// 是补丁号（D3D11.3 功能规范 11.7.9.1），R = (pid % 3) * 0.25 + 0.25。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
float4 main(float4 pos : SV_Position, uint pid : SV_PrimitiveID) : SV_Target
{
   const float r = (float)(pid % 3u) * 0.25f + 0.25f;

   return float4(r, 0.0f, 0.0f, 1.0f);
}
