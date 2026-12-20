// gpu-win/mesa/tests/vkgeom/tess_big_vs.vert：vkgeom 细分组 tess-instances-big 的顶点着色器
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 每个补丁控制点运行一次：位置原样传入（单位方格的四个角），颜色原样交给控制段，另把
// 实例号交给控制段。控制段按实例号决定这个补丁画不画、画在哪一格。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O tess_big_vs.vert -o tess_big_vs.spv
//   python ../tools/spv2h.py tess_big_vs.spv tess_big_vs_spv.h tess_big_vs_spv
#version 450

layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec3 a_col;

layout(location = 0) out vec3 v_col;
layout(location = 1) out uint v_inst;

void main() {
   v_col = a_col;
   v_inst = uint(gl_InstanceIndex);
   gl_Position = vec4(a_pos, 0.0, 1.0);
}
