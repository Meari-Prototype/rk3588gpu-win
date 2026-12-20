// -rplayers 两项共用的像素着色器：不写渲染目标，每个像素对 u0 原始缓冲里第 layer 个
// 32 位计数原子加 1。缓冲有 256 项，layer 取自顶点段的属性，不超过 255。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
RWByteAddressBuffer counts : register(u0);

void main(float4 pos : SV_Position, nointerpolation uint layer : LAYER)
{
   counts.InterlockedAdd(layer * 4u, 1u);
}
