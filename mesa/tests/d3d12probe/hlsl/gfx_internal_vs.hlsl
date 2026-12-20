// 顶点着色器：没有输入，只输出 SV_Position。
// 与运行时在 11_0 设备上建内部图形管线用的顶点着色器同形：输入签名 0 项、输出 1 项。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
float4 main() : SV_Position
{
   return float4(0.0f, 0.0f, 0.0f, 1.0f);
}
