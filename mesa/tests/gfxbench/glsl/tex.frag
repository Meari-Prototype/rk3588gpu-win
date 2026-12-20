// gpu-win/mesa/tests/gfxbench/glsl/tex.frag：tex 场景，与 hlsl/bench.hlsl 的 ps_tex 对应。
// 像素 (px,py) 取纹素 (px,py)、(px+1,py)、(px,py+1)、(px+1,py+1) 的中心各采一次，取四者平均。
// gl_FragCoord 在像素中心是 (px+0.5, py+0.5)，除以纹理边长正好是纹素中心。
// 生成：glslc --target-env=vulkan1.1 -O tex.frag -o ../tex_frag.spv
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#version 450

layout(location = 0) out vec4 out_color;
layout(set = 0, binding = 0) uniform sampler2D in_tex;

void main()
{
   vec2 st = vec2(1.0 / 1024.0, 1.0 / 1024.0);
   vec2 uv = gl_FragCoord.xy / 1024.0;
   vec4 c = texture(in_tex, uv)
          + texture(in_tex, uv + vec2(st.x, 0.0))
          + texture(in_tex, uv + vec2(0.0, st.y))
          + texture(in_tex, uv + st);
   out_color = c * 0.25;
}
