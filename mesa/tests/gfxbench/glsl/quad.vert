// gpu-win/mesa/tests/gfxbench/glsl/quad.vert：draws 场景的方块顶点，与 hlsl/bench.hlsl 的
// vs_quad 对应。顶点是像素坐标（左上角原点），换成裁剪空间；Vulkan 的裁剪空间 y 向下，
// 所以不翻转。
// 生成：glslc --target-env=vulkan1.1 -O quad.vert -o ../quad_vert.spv
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#version 450

layout(location = 0) in vec2 in_px;

void main()
{
   gl_Position = vec4(in_px.x / 960.0 - 1.0, in_px.y / 540.0 - 1.0, 0.0, 1.0);
}
