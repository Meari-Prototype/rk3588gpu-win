// 顶点着色器（vs_6_0）：gts_adj 的顶点。输入装配读 POSITION（R32G32_FLOAT，渲染
// 目标的像素坐标，原点在左上角、y 向下）与 COLOR（R32G32B32A32_FLOAT），步长 24
// 字节。像素坐标换成 64×64 渲染目标上的 NDC：x / 32 - 1、1 - y / 32；颜色原样传出。
// 两种情形共用这一份：没有几何段时直接进光栅化，带几何段时作几何段的输入。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct VS_IN
{
   float2 pos : POSITION;
   float4 color : COLOR;
};

struct VS_OUT
{
   float4 pos : SV_Position;
   float4 color : COLOR0;
};

VS_OUT main(VS_IN i)
{
   VS_OUT o;

   o.pos = float4(i.pos.x / 32.0f - 1.0f, 1.0f - i.pos.y / 32.0f, 0.0f, 1.0f);
   o.color = i.color;
   return o;
}
