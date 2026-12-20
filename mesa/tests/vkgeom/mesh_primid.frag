// gpu-win/mesa/tests/vkgeom/mesh_primid.frag：mesh-primid 的片元段，把图元号换成红色分量。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 红色分量 = (gl_PrimitiveID - 100) × 12 + 40，绿、蓝为 0。网格段给方块 b 的两个三角写 100 + 2b 与
// 100 + 2b + 1，所以红色分量是 (2b) × 12 + 40 与 (2b+1) × 12 + 40：两个三角的红色不同，读回能区分
// 它们各自拿到了哪个图元号。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.5）：
//   glslc --target-env=vulkan1.2 -fshader-stage=frag mesh_primid.frag -o mesh_primid_fs.spv
//   python ../tools/spv2h.py mesh_primid_fs.spv mesh_primid_fs_spv.h mesh_primid_fs_spv
#version 450

layout(location = 0) out vec4 o_col;

void
main()
{
   const int r = (gl_PrimitiveID - 100) * 12 + 40;
   o_col = vec4(float(r) / 255.0, 0.0, 0.0, 1.0);
}
