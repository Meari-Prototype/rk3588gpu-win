// fxc: /T ps_5_0 /E main
// 类数据成员：两个实现各有一个 float4 成员，实现里经 this 读它。
// this[0].yxyy 的后半是常量缓冲槽与向量偏移，cb[r.y + 0][r.x + 0] 读成员。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
interface IVal
{
    float4 Get();
};

class A : IVal
{
    float4 v;
    float4 Get() { return v; }
};

class B : IVal
{
    float4 v;
    float4 Get() { return v * 2; }
};

IVal g;

float4 main() : SV_Target
{
    return g.Get();
}
