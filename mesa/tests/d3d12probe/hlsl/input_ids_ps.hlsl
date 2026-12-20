// 像素着色器（-input 的 input_ids、input_ids_dxbc 与 input_gs 的第一份管线）：把顶点段
// 以 nointerpolation 传来的 uint4 原样写进 R32G32B32A32_UINT 渲染目标。同时声明
// SV_Position：运行时的阶段链接按输入寄存器与上一阶段输出的寄存器对位，两边声明同样的
// 系统值才能对上（与 draw_sysval_ps 同一写法）。
// 同一份源码由 fxc 按 ps_5_0 再编一份给 input_ids_dxbc。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
uint4 main(float4 pos : SV_Position, nointerpolation uint4 ids : IDS) : SV_Target
{
   return ids;
}
