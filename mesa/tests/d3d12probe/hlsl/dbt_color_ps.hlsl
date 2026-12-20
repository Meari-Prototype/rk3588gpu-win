// -dbt 的测试遍：深度范围通过的像素写不透明绿色，其余像素保持清除后的黑色。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
float4 main() : SV_Target
{
   return float4(0.0f, 1.0f, 0.0f, 1.0f);
}
