// gpu-win/mesa/tests/gfxbench/glsl/geom.vert：geom 场景的三角形，与 hlsl/bench.hlsl 的
// vs_geom 对应。第 t 个三角形在格子 (t%1024, t/1024)，格子宽 1920/1024、高 1080/1024 像素，
// 三个顶点为格子原点加 (0,0)、(1.5,0)、(0,1.0) 像素；不用顶点缓冲。
// Vulkan 的裁剪空间 y 向下，像素 y 直接换算，不翻转。
// 生成：glslc --target-env=vulkan1.1 -O geom.vert -o ../geom_vert.spv
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#version 450

void main()
{
   uint t = uint(gl_VertexIndex) / 3u;
   uint k = uint(gl_VertexIndex) % 3u;
   vec2 cell = vec2(float(t % 1024u), float(t / 1024u));
   vec2 origin = cell * vec2(1920.0 / 1024.0, 1080.0 / 1024.0);
   vec2 corner = k == 0u ? vec2(0.0, 0.0) : (k == 1u ? vec2(1.5, 0.0) : vec2(0.0, 1.0));
   vec2 px = origin + corner;
   gl_Position = vec4(px.x / 960.0 - 1.0, px.y / 540.0 - 1.0, 0.0, 1.0);
}
