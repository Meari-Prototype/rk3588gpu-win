// -gsh 的 gsh_pssv 第二项：写 SV_DepthGreaterEqual。翻译库另加 DepthGreater
// 执行模式（系统值表见 d3d12probe_gsh.h 的 gsh_pssv 一段）。不读 SV_Position：写 oDepthGE 的像素段
// 若读位置，dxc 要求位置按 centroid 或按采样插值。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct PSOut {
   float4 color : SV_Target0;
   float depth : SV_DepthGreaterEqual;
};

PSOut main()
{
   PSOut o;
   o.color = float4(0.25, 0.5, 0.75, 1.0);
   o.depth = 0.5f;
   return o;
}
