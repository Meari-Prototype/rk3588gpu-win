// gpu-win/mesa/tests/vkgeom/provoke.vert：按 provoking vertex 模式取平直 varying 的顶点段
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 每个顶点带自己的颜色，输出拿 flat 修饰：三个点的颜色不同，光栅化后整片三角形只剩挑中那个顶点的颜色。
// 挑第一个还是最后一个顶点由 VkPipelineRasterizationProvokingVertexStateCreateInfoEXT 决定。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O provoke.vert -o provoke.spv
//   python ../tools/spv2h.py provoke.spv provoke_spv.h provoke_spv
#version 450

layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec3 a_col;

layout(location = 0) flat out vec3 v_col;

void main() {
   v_col = a_col;
   gl_Position = vec4(a_pos, 0.0, 1.0);
}
