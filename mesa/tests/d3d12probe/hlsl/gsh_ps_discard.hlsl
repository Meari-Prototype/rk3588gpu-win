// -gsh 的 gsh_pssv 第七项：discard。D3D12 的语义是按辅助线程继续执行、丢弃输出，
// 翻译库把它译成 OpDemoteToHelperInvocation（降为辅助线程选项恒开）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
float4 main(float4 pos : SV_Position) : SV_Target
{
   if (pos.x < 0.0f)
      discard;
   return float4(0.5, 0.5, 0.5, 1.0);
}
