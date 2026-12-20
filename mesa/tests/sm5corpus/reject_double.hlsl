// fxc: /T ps_5_0 /E main
// 双精度运算：ftod、dmul、ddiv、dadd、dtof。预期翻译回错并写出操作码名。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
double f(double a, double b)
{
    return a * b + a / b;
}
float4 main(float4 p : SV_Position) : SV_Target
{
    double d = f((double)p.x, (double)p.y);
    return float4((float)d, 0, 0, 1);
}
