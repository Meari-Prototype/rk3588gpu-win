// gpu-win/mesa/tests/vkgeom/xfb_vs_polymode.vert：没有几何段时顶点段带流输出、多边形模式 LINE 的用例（gs-polymode-vsxfb）
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 0 号流输出缓冲（跨度 32 字节）：偏移 0 是 gl_Position，偏移 16 是颜色。捕获 gl_Position 是为了核对流输出
// 拿到的是顶点段写的原位置；颜色同时交给片元段（geom_fs.frag 按 location 0 读 vec3）。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O xfb_vs_polymode.vert -o xfb_vs_polymode.spv
//   python ../tools/spv2h.py xfb_vs_polymode.spv xfb_vs_polymode_spv.h xfb_vs_polymode_spv
#version 450

layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec3 a_col;

layout(location = 0, xfb_buffer = 0, xfb_offset = 16, xfb_stride = 32) out vec4 v_col;

layout(xfb_buffer = 0, xfb_offset = 0) out gl_PerVertex {
   vec4 gl_Position;
};

void main() {
   v_col = vec4(a_col, 1.0);
   gl_Position = vec4(a_pos, 0.0, 1.0);
}
