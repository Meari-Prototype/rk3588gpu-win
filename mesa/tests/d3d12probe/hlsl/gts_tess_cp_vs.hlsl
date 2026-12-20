// 顶点着色器（vs_6_0）：gts_tess_cp 的控制点。输入装配读 VALUE0（R32_FLOAT，步长
// 4 字节）：第 e 个顶点的值是 e+1（e 是全局顶点号，探针侧的上传缓冲给出）。值放进
// POSITION 的 x 传给外壳段求和；其余分量置 0（像素不判）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct VS_IN
{
   float v : VALUE;
};
struct VS_OUT
{
   float4 pos : POSITION;
};

VS_OUT main(VS_IN i)
{
   VS_OUT o;

   o.pos = float4(i.v, 0.0f, 0.0f, 1.0f);
   return o;
}
