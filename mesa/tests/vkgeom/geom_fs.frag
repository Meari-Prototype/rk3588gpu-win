// gpu-win/mesa/tests/vkgeom/geom_fs.frag：vkgeom 的片元着色器
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 只把几何段给出的颜色写到颜色附件。几何段给同一图元的所有顶点同一个颜色，所以插值结果恒定。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O geom_fs.frag -o geom_fs.spv
//   python ../tools/spv2h.py geom_fs.spv geom_fs_spv.h geom_fs_spv
#version 450

layout(location = 0) in vec3 v_col;
layout(location = 0) out vec4 o_col;

void main() {
   o_col = vec4(v_col, 1.0);
}
