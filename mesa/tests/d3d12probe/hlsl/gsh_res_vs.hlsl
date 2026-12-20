// -gsh 的 gsh_res 的顶点段：读 b0 的常量缓冲。根签名给顶点可见一个根 CBV b0，
// 与像素可见的那个 b0 分成两个根参数（可见性不同，同一空间与寄存器）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
cbuffer VertexConstants : register(b0, space0)
{
   float4 offset;
};

struct VSOut {
   float4 pos : SV_Position;
   float4 color : COLOR0;
};

VSOut main()
{
   VSOut o;
   o.pos = float4(offset.xyz, 1.0f);
   o.color = offset;
   return o;
}
