// gpu-win/mesa/tests/vkgeom/xfb_vs_nopos.vert：只有顶点着色器、只写流输出、不写 gl_Position
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 一个带 xfb_buffer 与 xfb_offset 的输出块，成员是 vec4 var[2][2]，占 64 字节、4 个 location。
// 形状取 Vulkan CTS dEQP-VK.transform_feedback.fuzz.2_level_array.vec4.vertex：前三个向量是那条用例的常数；
// 第四个向量取顶点属性（位置 x、y 与颜色的红色分量）加常数 12，用来同时核对软件顶点着色器读到的属性。
// 着色器不写 gl_Position，管线没有片元段、开 rasterizerDiscardEnable：只做流输出，没有图元可画。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O xfb_vs_nopos.vert -o xfb_vs_nopos.spv
//   python ../tools/spv2h.py xfb_vs_nopos.spv xfb_vs_nopos_spv.h xfb_vs_nopos_spv
#version 450

layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec3 a_col;

layout(location = 0, xfb_buffer = 0, xfb_offset = 0) out Block {
   vec4 var[2][2];
};

void main() {
   var[0][0] = vec4(-89.0, 30.0, -70.0, -60.0);
   var[0][1] = vec4(72.0, -102.0, -100.0, 84.0);
   var[1][0] = vec4(-31.0, 68.0, 104.0, 14.0);
   var[1][1] = vec4(a_pos, a_col.r, 12.0);
}
