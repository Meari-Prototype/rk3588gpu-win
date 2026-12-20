// gpu-win/mesa/tests/vkgeom/rast_clip.vert：裁剪距离用例，顶点段写 8 个裁剪距离
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 0 号裁剪距离取 NDC 的 x：图元在 x < 0 的一半被裁掉，读回的左半幅是清屏色、右半幅是图元颜色。
// 1～7 号固定写 1.0（在内侧），用来把 8 个槽都写满：数组个数是 8 时，驱动要按 8 个槽降低。
// 裁剪点落在 x = 0 这条像素边界上，没有半像素的取整歧义。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O rast_clip.vert -o rast_clip.spv
//   python ../tools/spv2h.py rast_clip.spv rast_clip_spv.h rast_clip_spv
// 显式重声明 gl_PerVertex 块：不能省。不重声明时 glslc 会给 gl_ClipDistance 与 gl_CullDistance
// 各留一个成员（没写的那个是 1 个），两个数组的个数相加是 9，超过设备的
// maxCombinedClipAndCullDistances（8），校验层按 VUID-RuntimeSpirv-maxCombinedClipAndCullDistances-00710 报错。
// 本文件只列 Position、PointSize 与 ClipDistance 三项，编出来的 SPIR-V 里就没有 CullDistance。
#version 450

layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec3 a_col;

layout(location = 0) out vec3 v_col;

out gl_PerVertex {
   vec4 gl_Position;
   float gl_PointSize;
   float gl_ClipDistance[8];
};

void main() {
   v_col = a_col;
   gl_Position = vec4(a_pos, 0.0, 1.0);
   gl_ClipDistance[0] = a_pos.x;
   gl_ClipDistance[1] = 1.0;
   gl_ClipDistance[2] = 1.0;
   gl_ClipDistance[3] = 1.0;
   gl_ClipDistance[4] = 1.0;
   gl_ClipDistance[5] = 1.0;
   gl_ClipDistance[6] = 1.0;
   gl_ClipDistance[7] = 1.0;
}
