// gpu-win/mesa/tests/vkgeom/rast_cull.vert：剔除距离用例，顶点段写 8 个剔除距离
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 0 号剔除距离取 NDC 的 x：三个顶点都小于 0 的图元整块剔除，都大于 0 的图元正常画。
// 规范只说"某个剔除距离对图元的所有顶点都为负时丢弃整个图元"，不按它裁剪，所以画出来的图元是完整的。
// 1～7 号固定写 1.0，把 8 个槽都写满。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O rast_cull.vert -o rast_cull.spv
//   python ../tools/spv2h.py rast_cull.spv rast_cull_spv.h rast_cull_spv
// 显式重声明 gl_PerVertex 块：不能省。不重声明时 glslc 会给 gl_ClipDistance 与 gl_CullDistance
// 各留一个成员（没写的那个是 1 个），两个数组的个数相加是 9，超过设备的
// maxCombinedClipAndCullDistances（8），校验层按 VUID-RuntimeSpirv-maxCombinedClipAndCullDistances-00710 报错。
// 本文件只列 Position、PointSize 与 CullDistance 三项，编出来的 SPIR-V 里就没有 ClipDistance。
#version 450

layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec3 a_col;

layout(location = 0) out vec3 v_col;

out gl_PerVertex {
   vec4 gl_Position;
   float gl_PointSize;
   float gl_CullDistance[8];
};

void main() {
   v_col = a_col;
   gl_Position = vec4(a_pos, 0.0, 1.0);
   gl_CullDistance[0] = a_pos.x;
   gl_CullDistance[1] = 1.0;
   gl_CullDistance[2] = 1.0;
   gl_CullDistance[3] = 1.0;
   gl_CullDistance[4] = 1.0;
   gl_CullDistance[5] = 1.0;
   gl_CullDistance[6] = 1.0;
   gl_CullDistance[7] = 1.0;
}
