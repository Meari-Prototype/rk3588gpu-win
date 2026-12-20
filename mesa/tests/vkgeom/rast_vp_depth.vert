// gpu-win/mesa/tests/vkgeom/rast_vp_depth.vert：深度夹取用例，顶点段写视口号并把 z 放到 NDC 的 [0,1] 之外
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 位置按 NDC 传入。程序传的是覆盖整个视口的三角形 (-1,-1)、(3,-1)、(-1,3)：视口大小由程序按像素给，
// 三角形在裁剪体外的部分被裁掉，可见部分正好铺满视口。z 取 1.5，在 NDC 的 [0,1] 之外：深度夹取打开时
// 这一块不被 z 裁掉，写进去的深度按所属视口的 maxDepth 夹住；关掉时整块被裁掉，像素保持清屏色。
// 视口号取实例号（两个实例依次写 0、1），程序建两个视口、深度范围不同。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O rast_vp_depth.vert -o rast_vp_depth.spv
//   python ../tools/spv2h.py rast_vp_depth.spv rast_vp_depth_spv.h rast_vp_depth_spv
// 顶点段写 gl_ViewportIndex 要这个扩展（Vulkan 的 GLSL 里没有内置的开关，glslc 认这一条）。
#version 450
#extension GL_ARB_shader_viewport_layer_array : require

layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec3 a_col;

layout(location = 0) out vec3 v_col;

void main() {
   v_col = a_col;
   gl_ViewportIndex = gl_InstanceIndex;
   gl_Position = vec4(a_pos, 1.5, 1.0);
}
