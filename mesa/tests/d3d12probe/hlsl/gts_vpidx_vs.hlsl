// 顶点段直接写视口号的着色器（vs_6_0）：按 SV_VertexID 输出两个各自覆盖整张 NDC 的
// 大三角形，前三个顶点的 SV_ViewportArrayIndex 为 0、后三个为 1。三角形列表
// Draw(6, 1, 0, 0)，前一个三角形铺满视口 0、后一个铺满视口 1。翻译库把它译成
// Vulkan 的 ViewportIndex 内建输出，另加 ShaderViewportIndexLayerEXT 与
// MultiViewport 两项能力，顶点段本身不需要几何段。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct VSOut {
   float4 position : SV_Position;
   uint viewport : SV_ViewportArrayIndex;
};

VSOut main(uint id : SV_VertexID)
{
   VSOut o;
   const uint corner = id % 3;

   // 两个三角形用同一组角：左下、右下远角、左上远角；远角取 3 使斜边落在 NDC 之外，
   // 一个三角形就盖住整张 NDC。视口号决定它画进哪一个视口：每个视口各画满一次，
   // 只有视口号经光栅化选中视口与裁剪框时左右两半才各得一种颜色。
   o.position = corner == 0 ? float4(-1.0, -1.0, 0.5, 1.0)
              : corner == 1 ? float4(3.0, -1.0, 0.5, 1.0)
                            : float4(-1.0, 3.0, 0.5, 1.0);
   o.viewport = id < 3 ? 0 : 1;
   return o;
}
