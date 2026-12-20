// gpu-win/mesa/tests/vkgeom/inst_diag_vs.vert：逐实例属性的诊断用顶点着色器
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 取数与 inst_vs.vert 相同：位置与颜色都从按实例前进的顶点缓冲取（绑定的 inputRate 是
// VK_VERTEX_INPUT_RATE_INSTANCE）。另把实例号与取到的两个属性原值交给几何段，几何段写进
// 存储缓冲，程序读回后逐实例打印：实例号对不对、取到的是第几项、几何段有没有运行到。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O inst_diag_vs.vert -o inst_diag_vs.spv
//   python ../tools/spv2h.py inst_diag_vs.spv inst_diag_vs_spv.h inst_diag_vs_spv
#version 450

layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec3 a_col;

layout(location = 0) out vec3 v_col;
layout(location = 1) flat out uint v_inst;
layout(location = 2) out vec2 v_pos;

void main() {
   v_col = a_col;
   v_inst = uint(gl_InstanceIndex);
   v_pos = a_pos;
   gl_Position = vec4(a_pos, 0.0, 1.0);
}
