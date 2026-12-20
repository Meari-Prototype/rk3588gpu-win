// fxc: /T ps_4_0 /E main
// SM4 的条件调用：函数放在分支里，fxc 10.1 内联后剩下 if 与两个等价流，没有 callc。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
float4 Helper(float4 x)
{
    return x + 1.0f;
}

float4 main(float4 p : SV_Position, float c : TEXCOORD0) : SV_Target
{
    float4 r = p;
    if (c > 0.5f)
        r = Helper(p);
    return r;
}
