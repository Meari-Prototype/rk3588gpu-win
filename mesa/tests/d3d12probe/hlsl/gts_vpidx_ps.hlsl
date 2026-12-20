// 读视口号的像素着色器（ps_6_0）：视口号 0 输出红色，1 输出绿色。视口号由顶点段
// 写，这里按平直插值读，与 gts_vpidx_vs 配合使用。输入结构与 gts_vpidx_vs 的输出
// 结构相同（SV_Position 在前，SV_ViewportArrayIndex 在后）：D3D12 建管线状态时要求
// 同一语义在前后两段的签名里落在同一个寄存器，只声明视口号时它落在寄存器 0，与顶点
// 段的寄存器 1 不符，运行时以 E_INVALIDARG 拒绝建管线状态。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct PSIn {
   float4 position : SV_Position;
   uint viewport : SV_ViewportArrayIndex;
};

float4 main(PSIn i) : SV_Target
{
   return i.viewport == 0 ? float4(1.0, 0.0, 0.0, 1.0)
                          : float4(0.0, 1.0, 0.0, 1.0);
}
