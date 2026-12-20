// gpu-win/mesa/tests/vkgeom/provoke.frag：把平直 varying 的颜色整片写出
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 与 provoke.vert 配对：颜色不做插值，整片三角形是同一个颜色，便于按 provoking vertex 模式判。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O provoke.frag -o provoke_fs.spv
//   python ../tools/spv2h.py provoke_fs.spv provoke_fs_spv.h provoke_fs_spv
#version 450

layout(location = 0) flat in vec3 v_col;
layout(location = 0) out vec4 o_col;

void main() {
   o_col = vec4(v_col, 1.0);
}
