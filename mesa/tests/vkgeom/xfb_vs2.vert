// gpu-win/mesa/tests/vkgeom/xfb_vs2.vert：没有几何着色器的流输出，位置与颜色分别写进两个缓冲
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 0 号缓冲只放位置（跨度 16 字节），1 号缓冲只放颜色（跨度 16 字节），用来验证多缓冲绑定。
// 开始流输出时两个缓冲各有一个计数缓冲，两个计数按各自缓冲的图元数推进。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O xfb_vs2.vert -o xfb_vs2.spv
//   python ../tools/spv2h.py xfb_vs2.spv xfb_vs2_spv.h xfb_vs2_spv
#version 450

layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec3 a_col;

layout(location = 0, xfb_buffer = 0, xfb_offset = 0, xfb_stride = 16) out vec4 f_pos;
layout(location = 1, xfb_buffer = 1, xfb_offset = 0, xfb_stride = 16) out vec4 f_col;

void main() {
   f_pos = vec4(a_pos, 0.0, 1.0);
   f_col = vec4(a_col, 1.0);
   gl_Position = f_pos;
}
