// fxc: /T ps_5_0 /E main
// 接口数组：下标取自常量缓冲，fcall 带数组下标与函数表下标。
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

cbuffer Params : register(b0)
{
    uint g_index;
};

IColor g_colors[2];

float4 main() : SV_Target
{
    return g_colors[g_index].Get();
}
