// gpu-win/mesa/tests/vkgeom/xfb_vs.vert：没有几何着色器时写流输出，顶点段把位置与颜色写进同一个缓冲
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 两个输出变量都绑 0 号流输出缓冲：位置在偏移 0，颜色在偏移 16，跨度 32 字节。
// gl_Position 用同一份位置，管线开 rasterizerDiscardEnable 时不光栅化，只做变换与流输出。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O xfb_vs.vert -o xfb_vs.spv
//   python ../tools/spv2h.py xfb_vs.spv xfb_vs_spv.h xfb_vs_spv
#version 450

layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec3 a_col;

layout(location = 0, xfb_buffer = 0, xfb_offset = 0, xfb_stride = 32) out vec4 f_pos;
layout(location = 1, xfb_buffer = 0, xfb_offset = 16) out vec4 f_col;

void main() {
   f_pos = vec4(a_pos, 0.0, 1.0);
   f_col = vec4(a_col, 1.0);
   gl_Position = f_pos;
}
