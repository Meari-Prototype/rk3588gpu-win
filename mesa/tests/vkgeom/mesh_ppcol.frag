// gpu-win/mesa/tests/vkgeom/mesh_ppcol.frag：-mesh 组 mesh-perprim 的片元段，读每图元颜色。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 输入按 perprimitiveEXT 声明：网格段用 perprimitiveEXT 输出同一个 location，一个图元的所有片元
// 取同一个值，与 provoking vertex 无关。GLSL 规定 perprimitiveEXT 不能带插值限定符。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.5）：
//   glslc --target-env=vulkan1.2 -fshader-stage=frag mesh_ppcol.frag -o mesh_ppcol.spv
//   python ../tools/spv2h.py mesh_ppcol.spv mesh_ppcol_spv.h mesh_ppcol_spv
#version 450
#extension GL_EXT_mesh_shader : require

layout(location = 0) in perprimitiveEXT vec3 p_col;
layout(location = 0) out vec4 o_col;

void main()
{
   o_col = vec4(p_col, 1.0);
}
