// -gsh 的 gsh_pssv 第一项：写 SV_Depth。翻译库发 FragDepth 内建变量与
// DepthReplacing 执行模式（系统值表见 d3d12probe_gsh.h 的 gsh_pssv 一段）。深度取常量：读 SV_Position
// 时 dxc 会为写深度的像素段要求按采样的插值方式，本项不引入那个约束。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct PSOut {
   float4 color : SV_Target0;
   float depth : SV_Depth;
};

PSOut main()
{
   PSOut o;
   o.color = float4(0.25, 0.5, 0.75, 1.0);
   o.depth = 0.5f;
   return o;
}
