// -gsh 的 gsh_reject 第二项：读 b0 的像素着色器，根签名只给顶点可见一个根 CBV b0。
// 像素段没有覆盖它的根参数，资源映射失败按翻译失败回 E_INVALIDARG（按翻译库的
// 可见性匹配规则）。这一项排在最后：运行时在驱动入口返回 E_INVALIDARG 时移除设备。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
cbuffer PixelConstants : register(b0, space0)
{
   float4 tint;
};

float4 main(float4 pos : SV_Position) : SV_Target
{
   return tint;
}
