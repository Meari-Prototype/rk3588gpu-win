// 像素着色器：按 SV_ViewID 输出两种颜色，视图 0 为暗红（0.25、0、0、1），
// 视图 1 为暗绿（0、0.5、0、1）。视图实例化要求着色器模型 6.1，本份按 ps_6_1 编。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
float4 main(uint vid : SV_ViewID) : SV_Target
{
   return (vid == 0u) ? float4(0.25f, 0.0f, 0.0f, 1.0f) : float4(0.0f, 0.5f, 0.0f, 1.0f);
}
