// fxc: /T ps_5_0 /E main
// SV_DepthLessEqual 输出：oDepthLE。带 SV_SampleIndex 才允许按采样频率运行。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
float main(float4 p : SV_Position, uint sid : SV_SampleIndex) : SV_DepthLessEqual
{
    return p.z * 0.5 + (float)sid;
}
