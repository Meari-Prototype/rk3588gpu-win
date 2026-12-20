// fxc: /T ps_5_0 /E main
// 接口数组 + 类成员：下标来自常量缓冲，函数体里 this[r.x + 基址] 取该实例的指针，
// 一个实现用类成员纹理，另一个用类数据成员（经 this 读常量缓冲）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
cbuffer Params : register(b0)
{
    uint g_i;
};

interface IVal
{
    float4 Get(float2 uv);
};

class A : IVal
{
    Texture2D tex;
    SamplerState samp;
    float4 Get(float2 uv) { return tex.Sample(samp, uv); }
};

class B : IVal
{
    float4 v;
    float4 Get(float2 uv) { return v + float4(uv, 0, 0); }
};

IVal arr[2];

float4 main(float2 uv : TEXCOORD0) : SV_Target
{
    return arr[g_i].Get(uv);
}
