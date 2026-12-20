// -gsh 的 gsh_pssv 第三项：输出 SV_Coverage。翻译库发 SampleMask 内建变量
// （系统值表见 d3d12probe_gsh.h 的 gsh_pssv 一段）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct PSOut {
   float4 color : SV_Target0;
   uint coverage : SV_Coverage;
};

PSOut main()
{
   PSOut o;
   o.color = float4(1.0, 0.0, 0.0, 1.0);
   o.coverage = 0xFFu;
   return o;
}
