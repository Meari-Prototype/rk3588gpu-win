// fxc: /T ps_5_0 /E main
// 一个接口两个实现，按接口变量动态选：dcl_function_body、dcl_function_table 与 fcall。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
interface IColor
{
    float4 Get();
};

class Red : IColor
{
    float4 Get() { return float4(1, 0, 0, 1); }
};

class Green : IColor
{
    float4 Get() { return float4(0, 1, 0, 1); }
};

IColor g_color;

float4 main() : SV_Target
{
    return g_color.Get();
}
