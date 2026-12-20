// gpu-win/mesa/tests/vkgeom/sidefx_vs.vert：有副作用的顶点着色器
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 顶点段做两件有副作用的事，判据都从存储缓冲读回：
//   1. 按顶点号写一个槽：store[gl_VertexIndex] = gl_VertexIndex * 3 + 1。同一个顶点号写多次都写同一个值，
//      所以程序可以按"每个槽只有一个取值"核对；槽号取 gl_VertexIndex（非索引绘制含 firstVertex，
//      带索引时是索引值加 vertexOffset）。
//   2. 原子加 1：每个顶点调用加一次，程序按顶点数 × 实例数核对计数。
// 位置按亚像素级别（1e-6 NDC，约 3e-5 像素）随实例号错开：实例号进了着色器，驱动就不能把几个实例的顶点调用
// 合并成一次。不读实例号时 NVIDIA 上实测 6 个顶点 3 个实例只运行了 6 次调用，原子计数少了两倍；错开的量远小于
// 1 像素，画面判定与实例数无关。
// 槽数上限 4096 与程序里的 SIDEFX_STORE_LEN 一致；超过上限的线程不写，免得越界。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O sidefx_vs.vert -o sidefx_vs.spv
//   python ../tools/spv2h.py sidefx_vs.spv sidefx_vs_spv.h sidefx_vs_spv
#version 450

layout(std430, set = 0, binding = 0) buffer Store { uint store[]; };
layout(std430, set = 0, binding = 1) buffer Counters { uint counter; };

layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec3 a_col;

layout(location = 0) out vec3 v_col;

void main() {
   const uint id = uint(gl_VertexIndex);
   if (id < 4096u)
      store[id] = id * 3u + 1u;
   atomicAdd(counter, 1u);

   v_col = a_col;
   gl_Position = vec4(a_pos + vec2(float(gl_InstanceIndex) * 1e-6, 0.0), 0.0, 1.0);
}
