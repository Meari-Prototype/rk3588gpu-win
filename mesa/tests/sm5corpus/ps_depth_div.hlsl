// fxc: /T ps_5_0 /E main
// 算术指令写深度输出：fxc 对除法直接发 div oDepth, v1.z, v1.w（与 Unigine Superposition 的两个像素着色器同一形状）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
float main(float4 p : SV_Position, float4 c : TEXCOORD0) : SV_Depth
{
    return c.z / c.w;
}
