// gpu-win/mesa/tests/vkgeom/xfb_vs_stride.vert：没有几何着色器时写流输出，0 号 XfbBuffer 的步长是 2048 字节
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 与 xfb_vs.vert 相同的两个输出，0 号 XfbBuffer 的步长是 2048 字节：D3D11 与 D3D12 的
// 合法上限（D3D11_SO_BUFFER_MAX_STRIDE_IN_BYTES），Vulkan 的
// maxTransformFeedbackStreamDataSize 也是 2048。位置在偏移 0、颜色在偏移 16，同一行的
// 其余字节不写。gl_Position 用同一份位置，管线开 rasterizerDiscardEnable 时不光栅化，
// 只做变换与流输出。
//
// glslc 对 xfb_stride 的检查按 GL 的 gl_MaxTransformFeedbackInterleavedComponents（64 个
// 分量，256 字节）拒收 2048，所以先按 32 编出，再把 SPIR-V 里三处 XfbStride 装饰的字面量
// 写成 2048：SPIR-V 只把这一项交给设备限值 maxTransformFeedbackStreamDataSize 检查。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O xfb_vs_stride.vert -o xfb_vs_stride.spv  （先按 stride 32）
//   内联脚本把三处 XfbStride 的字面量 32 写成 2048
//   python ../tools/spv2h.py xfb_vs_stride.spv xfb_vs_stride_spv.h xfb_vs_stride_spv
#version 450

layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec3 a_col;

layout(location = 0, xfb_buffer = 0, xfb_offset = 0, xfb_stride = 2048) out vec4 f_pos;
layout(location = 1, xfb_buffer = 0, xfb_offset = 16) out vec4 f_col;

void main() {
   f_pos = vec4(a_pos, 0.0, 1.0);
   f_col = vec4(a_col, 1.0);
   gl_Position = f_pos;
}
