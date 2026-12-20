// gpu-win/mesa/tests/vkgeom/inst_vs.vert：逐实例属性的顶点着色器
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 位置与颜色都从逐实例的顶点缓冲取（绑定的 inputRate 是 VK_VERTEX_INPUT_RATE_INSTANCE），
// 不读 gl_InstanceIndex：每个实例画在哪里只由取到的那一项属性决定。取错项时各实例的方块
// 叠在同一处、颜色相同。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O inst_vs.vert -o inst_vs.spv
//   python ../tools/spv2h.py inst_vs.spv inst_vs_spv.h inst_vs_spv
#version 450

layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec3 a_col;

layout(location = 0) out vec3 v_col;

void main() {
   v_col = a_col;
   gl_Position = vec4(a_pos, 0.0, 1.0);
}
