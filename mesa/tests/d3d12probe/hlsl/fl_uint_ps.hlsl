// 逻辑运算的管线使用 UINT 输出，与 R8G8B8A8_UINT 渲染目标匹配。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
uint4 main() : SV_Target
{
   return uint4(255, 255, 255, 255);
}
