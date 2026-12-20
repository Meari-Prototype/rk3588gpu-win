// 像素着色器：没有输入，输出一个常量颜色（0.25、0.5、0.75、1）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
float4 main() : SV_Target
{
   return float4(0.25f, 0.5f, 0.75f, 1.0f);
}
