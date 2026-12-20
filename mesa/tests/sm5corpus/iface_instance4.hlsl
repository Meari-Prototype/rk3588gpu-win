// fxc: /T ps_5_0 /E main
// 类实例号大于 3：选择下标跨到第二个 vec4（实例 4 与 5 是 vec4[1].x 与 .y）。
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

IColor arr[6];

float4 main() : SV_Target
{
    return arr[4].Get() + arr[5].Get();
}
