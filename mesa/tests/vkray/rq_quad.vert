// gpu-win/mesa/tests/vkray/rq_quad.vert：vkray 光线查询组的顶点段，盖满 16×16 的离屏渲染目标
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 不取顶点缓冲：按 gl_VertexIndex 取六个顶点的 NDC 坐标，画两个三角形盖满整个视口（视口与
// 裁剪框由程序按 16×16 设置）。像素段按 gl_FragCoord 换算光线下标，因此这里只保证每个像素
// 都有片元进来。输出不参与判定。
//
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.5）：
//   glslc --target-env=vulkan1.2 -O rq_quad.vert -o rq_quad.vert.spv
//   python ../tools/spv2h.py rq_quad.vert.spv rq_quad_vert_spv.h rq_quad_vert_spv
#version 460

const vec2 k_pos[6] = vec2[6](vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(-1.0, 1.0),
                              vec2(-1.0, 1.0), vec2(1.0, -1.0), vec2(1.0, 1.0));

void main()
{
   gl_Position = vec4(k_pos[gl_VertexIndex], 0.0, 1.0);
}
