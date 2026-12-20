// 顶点着色器：没有输入，每次调用输出 NDC 原点处的一个点。
// 点由几何着色器扩成四边形：gts_gs 扩成 16×16 像素的一块，gts_vp 扩成整个视口。
// 位置与顶点号无关，两个子测试都从同一处出发；点的位置经 SV_Position 传给几何着色器。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct GTSVertex
{
   float4 pos : SV_Position;
};

GTSVertex main()
{
   GTSVertex output;
   output.pos = float4(0.0f, 0.0f, 0.0f, 1.0f);
   return output;
}
