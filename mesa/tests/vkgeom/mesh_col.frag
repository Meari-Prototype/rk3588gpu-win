// gpu-win/mesa/tests/vkgeom/mesh_col.frag：-mesh 组的片元段，输出网格段写的每顶点颜色。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 除 mesh-perprim 之外的七项都用这一份：网格段把颜色写成每顶点输出（location 0），三角形的三个角
// 颜色相同，插值与否结果一致。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.5）：
//   glslc --target-env=vulkan1.2 -fshader-stage=frag mesh_col.frag -o mesh_col.spv
//   python ../tools/spv2h.py mesh_col.spv mesh_col_spv.h mesh_col_spv
#version 450

layout(location = 0) in vec3 v_col;
layout(location = 0) out vec4 o_col;

void main()
{
   o_col = vec4(v_col, 1.0);
}
