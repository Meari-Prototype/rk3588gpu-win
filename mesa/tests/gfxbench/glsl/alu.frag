// gpu-win/mesa/tests/gfxbench/glsl/alu.frag：alu 场景，与 hlsl/bench.hlsl 的 ps_alu 对应。
// 256 次 x = x*a + b，a、b 来自推送常量，取值在运行时给出，编译器不能折叠。
// 生成：glslc --target-env=vulkan1.1 -O alu.frag -o ../alu_frag.spv
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#version 450

layout(push_constant) uniform PC { vec4 ab; } pc;   // ab.xy = a、b
layout(location = 0) out vec4 out_color;

void main()
{
   vec4 x = vec4(0.5, 0.25, 0.75, 1.0);
   for (uint i = 0u; i < 256u; i++)
      x = x * pc.ab.x + pc.ab.y;
   out_color = x;
}
