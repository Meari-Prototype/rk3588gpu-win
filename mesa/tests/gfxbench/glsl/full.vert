// gpu-win/mesa/tests/gfxbench/glsl/full.vert：盖满渲染目标的三角形，与 hlsl/bench.hlsl 的
// vs_full 对应。顶点序号 0、1、2 给出 (-1,-1)、(3,-1)、(-1,3)，不用顶点缓冲。
// Vulkan 的裁剪空间 y 向下，像素坐标以左上角为原点，所以这里不翻转。
// 生成：glslc --target-env=vulkan1.1 -O full.vert -o ../full_vert.spv
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#version 450

void main()
{
   vec2 p = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
   gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
