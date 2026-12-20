// -gsh 的 gsh_pssv 第五项：写 SV_StencilRef。翻译库发 FragStencilRefEXT 内建、
// StencilRefReplacingEXT 执行模式与 StencilExportEXT 能力；驱动的图形编译不打开该
// 能力（PS-SYSVALS 的"PanVK 一侧"），SPIR-V 前端只按不支持警告，模板输出仍编进
// Mali 二进制，因此本驱动能建。1004 的 ShaderSpecifiedStencilRef 由图形管线状态的
// 能力回答报。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct PSOut {
   float4 color : SV_Target0;
   uint stencil : SV_StencilRef;
};

PSOut main()
{
   PSOut o;
   o.color = float4(0.25, 0.5, 0.75, 1.0);
   o.stencil = 0x3u;
   return o;
}
