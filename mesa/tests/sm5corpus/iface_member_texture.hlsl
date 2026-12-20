// fxc: /T ps_5_0 /E main
// 实现里读类成员（经 this）与类成员纹理：类实例的 this 数据与纹理基址。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
Texture2D g_tex : register(t0);
SamplerState g_samp : register(s0);

interface IFetch
{
    float4 Fetch(float2 uv);
};

class TexImpl : IFetch
{
    Texture2D tex;
    SamplerState samp;

    float4 Fetch(float2 uv)
    {
        return tex.Sample(samp, uv);
    }
};

class FlatImpl : IFetch
{
    float4 Fetch(float2 uv)
    {
        return float4(uv, 0, 1);
    }
};

IFetch g_fetch;

float4 main(float2 uv : TEXCOORD0) : SV_Target
{
    return g_fetch.Fetch(uv);
}
