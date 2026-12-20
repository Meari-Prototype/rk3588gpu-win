// 像素着色器：把 SV_ViewID 写进渲染目标的前三个通道（R 为视图号的四分之一，
// G 与 B 为 0.5）。vinst_sysval0 用 ViewInstanceCount 为 0 的管线状态核对读到的
// 视图号恒为 0：整张须是 R 0、G 128、B 128，与清除色（黑）可区分。
// 视图实例化要求着色器模型 6.1，本份按 ps_6_1 编。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
float4 main(uint vid : SV_ViewID) : SV_Target
{
   return float4((float)vid * 0.25f, 0.5f, 0.5f, 1.0f);
}
