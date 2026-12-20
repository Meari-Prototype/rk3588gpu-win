// -rq 组像素一支的顶点着色器：四个顶点盖满 16×16 的离屏渲染目标。
//
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：D12-TEST-P12X
//
// 按顶点号取四边形的角，摆到裁剪空间整张画面上（三角带）。没有顶点缓冲，也不读任何
// 资源；像素段由 rq_ps.hlsl 发光线。探针不比对渲染目标，只比对像素段写出的记录。

struct VsOut {
   float4 pos : SV_Position;
};

VsOut main(uint vid : SV_VertexID)
{
   const float2 corner = float2(vid & 1u, (vid >> 1u) & 1u);

   VsOut o;
   o.pos = float4(corner.x * 2.0f - 1.0f, corner.y * 2.0f - 1.0f, 0.0f, 1.0f);
   return o;
}
