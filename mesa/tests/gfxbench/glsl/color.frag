// gpu-win/mesa/tests/gfxbench/glsl/color.frag：draws 的每次绘制颜色，与 hlsl/bench.hlsl 的
// ps_color 对应。颜色由推送常量给出，已在 0..1 之间，直接输出。
// 生成：glslc --target-env=vulkan1.1 -O color.frag -o ../color_frag.spv
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#version 450

layout(push_constant) uniform PC { vec4 color; } pc;
layout(location = 0) out vec4 out_color;

void main()
{
   out_color = pc.color;
}
