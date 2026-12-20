// 像素着色器：没有输入，输出一个常量颜色。没有渲染目标时也可以建成管线状态。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
float4 main() : SV_Target
{
   return float4(0.25f, 0.5f, 0.75f, 1.0f);
}
