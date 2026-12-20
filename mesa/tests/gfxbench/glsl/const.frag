// gpu-win/mesa/tests/gfxbench/glsl/const.frag：fill 的常量颜色，与 hlsl/bench.hlsl 的
// ps_const 对应。源 alpha 0.5，混合按 SrcAlpha/InvSrcAlpha，叠层后收敛到 (63,127,191,255)。
// 生成：glslc --target-env=vulkan1.1 -O const.frag -o ../const_frag.spv
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#version 450

layout(location = 0) out vec4 out_color;

void main()
{
   out_color = vec4(0.25, 0.5, 0.75, 0.5);
}
