// gpu-win/mesa/tests/vkgeom/geom_vs.vert：vkgeom 的顶点着色器
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 位置按 NDC 传入（程序按像素坐标换算好），颜色每个三角形一个常量，原样交给几何段。
// 实例号在顶点段加进位置：几何段没有实例号内置变量。画布 64 像素时 0.5 NDC 是 16 像素。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O geom_vs.vert -o geom_vs.spv
//   python ../tools/spv2h.py geom_vs.spv geom_vs_spv.h geom_vs_spv
#version 450

layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec3 a_col;

layout(location = 0) out vec3 v_col;

void main() {
   v_col = a_col;
   gl_Position = vec4(a_pos + vec2(float(gl_InstanceIndex) * 0.5, 0.0), 0.0, 1.0);
}
