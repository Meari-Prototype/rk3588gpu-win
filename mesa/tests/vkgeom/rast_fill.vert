// gpu-win/mesa/tests/vkgeom/rast_fill.vert：线框与点填充用例的顶点段
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 只把位置与颜色传下去，并写点大小 1.0。多边形模式画点时，点大小取这个值；不写时大小由实现定，
// 判据就没法算准。填充模式的管线用这个着色器也不再受影响。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O rast_fill.vert -o rast_fill.spv
//   python ../tools/spv2h.py rast_fill.spv rast_fill_spv.h rast_fill_spv
#version 450

layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec3 a_col;

layout(location = 0) out vec3 v_col;

void main() {
   v_col = a_col;
   gl_PointSize = 1.0;
   gl_Position = vec4(a_pos, 0.0, 1.0);
}
