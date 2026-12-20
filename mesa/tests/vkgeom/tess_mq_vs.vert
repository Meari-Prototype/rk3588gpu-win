// gpu-win/mesa/tests/vkgeom/tess_mq_vs.vert：vkgeom tess-mq 的顶点着色器
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 与 tess_vs.vert 相同，另按实例号把补丁平移到自己的格子：实例 i 在第 i % 2 列、
// 第 i / 2 行，格宽与格高都是 0.5 NDC（64 像素的画布上是 16 像素）。同一次绘制的各个
// 实例因此互不重叠，一个实例画错不会被其它实例盖住。列数与格宽与 vkgeom.c 的
// MQ_COLS、MQ_CELL_PX 相同，改一处要两处一起改。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O tess_mq_vs.vert -o tess_mq_vs.spv
//   python ../tools/spv2h.py tess_mq_vs.spv tess_mq_vs_spv.h tess_mq_vs_spv
#version 450

layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec3 a_col;

layout(location = 0) out vec3 v_col;

void main() {
   const int cols = 2;
   const float cell = 0.5;
   vec2 offset = vec2(float(gl_InstanceIndex % cols), float(gl_InstanceIndex / cols)) * cell;
   v_col = a_col;
   gl_Position = vec4(a_pos + offset, 0.0, 1.0);
}
