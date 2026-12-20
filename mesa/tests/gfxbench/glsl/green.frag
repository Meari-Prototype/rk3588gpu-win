// gpu-win/mesa/tests/gfxbench/glsl/green.frag：geom 的绿色，与 hlsl/bench.hlsl 的 ps_green 对应。
// 生成：glslc --target-env=vulkan1.1 -O green.frag -o ../green_frag.spv
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#version 450

layout(location = 0) out vec4 out_color;

void main()
{
   out_color = vec4(0.0, 1.0, 0.0, 1.0);
}
