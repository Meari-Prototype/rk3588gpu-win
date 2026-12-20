// gpu-win/mesa/tests/vkgeom/rast_vp_vs.vert：多视口用例，顶点段按实例号写视口号
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 位置按 NDC 传入。程序传的是覆盖整个视口的三角形 (-1,-1)、(3,-1)、(-1,3)：视口大小由程序按像素给，
// 三角形在裁剪体外的部分被裁掉，可见部分正好铺满视口。
// 视口号取实例号：4 个实例依次写 0～3。程序建 4 个视口、每个视口配一个不同的裁剪框，核对每个视口
// 只画进自己的框里。gl_ViewportIndex 要不被写，图元才按 0 号视口画；写了就要按视口号取视口与裁剪框。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O rast_vp_vs.vert -o rast_vp_vs.spv
//   python ../tools/spv2h.py rast_vp_vs.spv rast_vp_vs_spv.h rast_vp_vs_spv
// 顶点段写 gl_ViewportIndex 要这个扩展（Vulkan 的 GLSL 里没有内置的开关，glslc 认这一条）。
#version 450
#extension GL_ARB_shader_viewport_layer_array : require

layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec3 a_col;

layout(location = 0) out vec3 v_col;

void main() {
   v_col = a_col;
   gl_ViewportIndex = gl_InstanceIndex;
   gl_Position = vec4(a_pos, 0.0, 1.0);
}
