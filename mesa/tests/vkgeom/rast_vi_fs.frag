// gpu-win/mesa/tests/vkgeom/rast_vi_fs.frag：非多视图渲染里读视图号用例的片元段
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 红、绿两个分量取图元颜色，蓝色分量写 0.25 × gl_ViewIndex。渲染没有打开多视图时规范规定
// gl_ViewIndex 是 0，蓝色应为 0；实现把层号 2 当成视图号时蓝色是 0.5（读回 128）。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O rast_vi_fs.frag -o rast_vi_fs.spv
//   python ../tools/spv2h.py rast_vi_fs.spv rast_vi_fs_spv.h rast_vi_fs_spv
// 读 gl_ViewIndex 要这个扩展，设备要打开 multiview 特性。
#version 450
#extension GL_EXT_multiview : require

layout(location = 0) in vec3 v_col;
layout(location = 0) out vec4 o_col;

void main() {
   o_col = vec4(v_col.rg, 0.25 * float(gl_ViewIndex), 1.0);
}
