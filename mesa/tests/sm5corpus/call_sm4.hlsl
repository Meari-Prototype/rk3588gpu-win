// fxc: /T ps_4_0 /E main
// SM4 的函数调用：fxc 10.1 忽略 [call] 属性并内联，字节码里没有 call；子程序由手写流核。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
float4 Helper(float4 x)
{
    return x * 2.0f;
}

float4 main(float4 p : SV_Position) : SV_Target
{
    return Helper(p);
}
