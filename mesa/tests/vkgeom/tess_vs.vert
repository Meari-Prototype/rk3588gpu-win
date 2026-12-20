// gpu-win/mesa/tests/vkgeom/tess_vs.vert：vkgeom 细分组的顶点着色器
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 每个补丁控制点运行一次：位置按 NDC 传入，颜色原样交给控制段。细分组不用实例号，
// 与几何组的 geom_vs 不同，这里不按 gl_InstanceIndex 错开位置。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O tess_vs.vert -o tess_vs.spv
//   python ../tools/spv2h.py tess_vs.spv tess_vs_spv.h tess_vs_spv
#version 450

layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec3 a_col;

layout(location = 0) out vec3 v_col;

void main() {
   v_col = a_col;
   gl_Position = vec4(a_pos, 0.0, 1.0);
}
