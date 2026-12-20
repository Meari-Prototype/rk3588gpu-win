// -sm6 的 sm60_wave_feed_vs：sm60_wave_ds 与 sm60_wave_gs 两项的顶点着色器。不用波操作，
// 只把顶点号交给下一段（外壳着色器的控制点或几何着色器的输入点）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
uint main(uint v : SV_VertexID) : FEED
{
   return v;
}
