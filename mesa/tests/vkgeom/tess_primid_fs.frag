// gpu-win/mesa/tests/vkgeom/tess_primid_fs.frag：tess-primid-fs 的片元着色器
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 细分之后没有几何段时，像素段读到的 gl_PrimitiveID 应当是补丁号：R =
// (gl_PrimitiveID % 3) * 0.25 + 0.25，G = 0.25，B = 0（由补丁号算式得出，
// 三个补丁的 R 是 64、128、191）。读到别的（比如光栅图元的序号）时三个补丁颜色
// 错，逐像素比对报错。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O tess_primid_fs.frag -o tess_primid_fs.spv
//   python ../tools/spv2h.py tess_primid_fs.spv tess_primid_fs_spv.h tess_primid_fs_spv
#version 450

layout(location = 0) out vec4 o_col;

void main() {
   float r = float(gl_PrimitiveID % 3) * 0.25 + 0.25;
   o_col = vec4(r, 0.25, 0.0, 1.0);
}
