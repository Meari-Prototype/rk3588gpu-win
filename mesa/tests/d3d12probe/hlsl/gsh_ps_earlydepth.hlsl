// -gsh 的 gsh_pssv 第六项：[earlydepthstencil] 强制提前深度。翻译库把程序标志
// 的 EARLY_DEPTH_STENCIL 位发成 EarlyFragmentTests 执行模式。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
[earlydepthstencil]
float4 main(float4 pos : SV_Position) : SV_Target
{
   return pos;
}
