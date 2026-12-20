// gpu-win/mesa/tests/vkgeom/rast_layer.vert：层号输出用例，顶点段按实例号写层号
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 层号取实例号：4 个实例各写一层，程序用 4 层的帧缓冲核对每层只有本实例的图元。
// 位置按实例号沿 x 右移 0.25 NDC（画布 64 像素时是 8 像素）：层号写错时，读回的那一层会看到别的实例的图元。
// 直接绘制与间接绘制用同一个着色器，两条录制路径的层号行为应当相同。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O rast_layer.vert -o rast_layer.spv
//   python ../tools/spv2h.py rast_layer.spv rast_layer_spv.h rast_layer_spv
// 顶点段写 gl_Layer 要这个扩展（Vulkan 的 GLSL 里没有内置的开关，glslc 认这一条）。
#version 450
#extension GL_ARB_shader_viewport_layer_array : require

layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec3 a_col;

layout(location = 0) out vec3 v_col;

void main() {
   v_col = a_col;
   gl_Layer = gl_InstanceIndex;
   gl_Position = vec4(a_pos + vec2(float(gl_InstanceIndex) * 0.25, 0.0), 0.0, 1.0);
}
