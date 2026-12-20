// 顶点着色器（vs_6_0）：gts_tess_primid 的控制点。3 个补丁各是一个 16×16 像素的
// 四边形：补丁 p 占第 16p～16p+15 列，实例 i 经 SV_InstanceID 整体下移 16×i 行。
// 控制点按 0 左上、1 右上、2 左下、3 右下排列，域段按同一次序双线性插值。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
float4 main(uint id : SV_VertexID, uint inst : SV_InstanceID) : POSITION
{
   const uint p = id / 4u;
   const uint c = id % 4u;
   const float x = (float)(16u * (p + (c & 1u)));
   const float y = (float)(16u * (inst + (c >> 1u)));

   return float4(x / 32.0f - 1.0f, 1.0f - y / 32.0f, 0.0f, 1.0f);
}
