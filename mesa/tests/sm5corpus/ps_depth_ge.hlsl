// fxc: /T ps_5_0 /E main
// SV_DepthGreaterEqual 输出：oDepthGE。带 SV_SampleIndex 才允许按采样频率运行。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
float main(float4 p : SV_Position, uint sid : SV_SampleIndex) : SV_DepthGreaterEqual
{
    return p.z * 0.5 + (float)sid;
}
