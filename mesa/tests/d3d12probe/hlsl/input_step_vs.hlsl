// 顶点着色器（-input 的 input_step 与 input_gs 的第二份管线）：输入布局七个元素——COL
// 在输入槽 0、按顶点、R32_FLOAT、一项 0；STEP1～STEP6 在输入槽 1～6、都是按实例的
// R32_UINT、步进率依次 0、1、2、3、7、0xffffffff。点的列取 SV_InstanceID（从 0 起，不含
// StartInstanceLocation）、行取 0；渲染目标 16×16，像素中心在 NDC 的
// ((x + 0.5) / 8 - 1, 1 - (y + 0.5) / 8)。COL 参与一次位置的 z（乘 1e-6，列号最大 15，
// z 至多 1.5e-5）：只取一次值，使编译器把它保留在输入签名里，布局的第 0 个元素因此是
// 被顶点段读取的按顶点元素。槽 1～4 的值以 nointerpolation 进第一个渲染目标的 uint4，
// 槽 5～6 的进第二个渲染目标（R32G32_UINT）的 uint2。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct VSInput
{
   float col : COL;
   uint e1 : STEP1;
   uint e2 : STEP2;
   uint e3 : STEP3;
   uint e4 : STEP4;
   uint e5 : STEP5;
   uint e6 : STEP6;
};

struct VSOutput
{
   float4 pos : SV_Position;
   nointerpolation uint4 lo : STEP14;
   nointerpolation uint2 hi : STEP56;
};

VSOutput main(VSInput input, uint iid : SV_InstanceID)
{
   VSOutput output;
   output.pos = float4(((float)iid + 0.5f) / 8.0f - 1.0f, 1.0f - 0.5f / 8.0f, input.col * 0.000001f, 1.0f);
   output.lo = uint4(input.e1, input.e2, input.e3, input.e4);
   output.hi = uint2(input.e5, input.e6);
   return output;
}
