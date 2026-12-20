// -gsh 的 gsh_pssv 第四项：读 SV_SampleIndex。翻译库发 SampleId 内建变量并置
// 按采样（系统值表见 d3d12probe_gsh.h 的 gsh_pssv 一段）；这一项的管线状态带 4 采样渲染目标。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
float4 main(uint index : SV_SampleIndex) : SV_Target
{
   float k = (float)index * 0.25f;
   return float4(k, k, k, 1.0f);
}
