// gpu-win/mesa/tests/vkgeom/rast_vp_oor.vert：视口号越界用例的顶点段
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 视口号取 15 + 实例号：程序只设 1 个视口，两个实例写的视口号都超过活动视口个数。
// 位置按实例号分两半：实例 0（视口号 15）铺满整个视口，实例 1（视口号 16）只铺视口的下半。
// 实例 1 后画，所以按 0 号视口画出来时上半是实例 0 的颜色、下半是实例 1 的颜色；
// 越界被丢弃时整幅是清屏色。两个取值各占一半，任一个处理不对都能看出来。
// 位置按 NDC 传入，程序传的是覆盖整个视口的三角形 (-1,-1)、(3,-1)、(-1,3)。
// 颜色取顶点属性：程序给两个实例各一组顶点（颜色不同），分两次绘制发出。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O rast_vp_oor.vert -o rast_vp_oor.spv
//   python ../tools/spv2h.py rast_vp_oor.spv rast_vp_oor_spv.h rast_vp_oor_spv
// 顶点段写 gl_ViewportIndex 要这个扩展（Vulkan 的 GLSL 里没有内置的开关，glslc 认这一条）。
#version 450
#extension GL_ARB_shader_viewport_layer_array : require

layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec3 a_col;

layout(location = 0) out vec3 v_col;

void main() {
   v_col = a_col;
   gl_ViewportIndex = 15 + gl_InstanceIndex;
   // 实例 1 把 NDC 的 y 从 [-1,1] 压到 [0,1]：帧缓冲的下一半，即视口的下半
   vec2 p = a_pos;
   if (gl_InstanceIndex == 1)
      p.y = p.y * 0.5 + 0.5;
   gl_Position = vec4(p, 0.0, 1.0);
}
