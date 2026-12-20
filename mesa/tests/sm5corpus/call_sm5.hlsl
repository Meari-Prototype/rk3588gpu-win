// fxc: /T ps_5_0 /E main
// SM5 的分支调用：两个函数都被 fxc 内联，只有 if/else；call、callc 由手写流核。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
float4 AddOne(float4 x)
{
    return x + 1.0f;
}

float4 MulTwo(float4 x)
{
    return x * 2.0f;
}

float4 main(float4 p : SV_Position, float c : TEXCOORD0) : SV_Target
{
    if (c > 0.5f)
        return AddOne(p);
    else
        return MulTwo(p);
}
