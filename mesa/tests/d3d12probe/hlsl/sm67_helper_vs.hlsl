// -sm6 的 sm67_helper_vs：点列表的一个顶点，放在 NDC (-0.75, 0.75)。在 4x4 的渲染
// 目标上，这个位置正是像素 (0, 0) 的中心，因此只有这一个像素被着色。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
float4 main(uint vid : SV_VertexID) : SV_Position
{
   (void)vid;
   return float4(-0.75f, 0.75f, 0.0f, 1.0f);
}
