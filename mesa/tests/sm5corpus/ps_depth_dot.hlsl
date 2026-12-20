// fxc: /T ps_5_0 /E main
// 点积写深度输出：dp3_sat oDepth, v1.xyzx, v2.xyzx，点积读源的全部分量，饱和照原指令。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
float main(float4 p : SV_Position, float3 a : TEXCOORD0, float3 b : TEXCOORD1) : SV_Depth
{
    return saturate(dot(a, b));
}
