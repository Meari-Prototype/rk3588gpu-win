// 域着色器（ds_6_0）：gts_tess_lines 的等值线域。域点是 (u, v)：u 是线上的位置
// （0～1），v 是线号除以线密度；第 i 条线（v = i/4）画在连续像素行 8+48v 的中心、
// 第 4 列左缘（x=4）到第 60 列左缘（x=60）之间。控制点的位置不进入这一项的判据，
// 只按补丁原样传过。运行时要求域段的补丁常量输入签名与外壳段的补丁常量输出签名
// 逐项一致，因此这里用同一个 HS_COUT 结构作为第一个参数（内容不读）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct DS_IN
{
   float4 pos : POSITION;
};
struct HS_COUT
{
   float tf[2] : SV_TessFactor;
};
struct DS_OUT
{
   float4 pos : SV_Position;
};

[domain("isoline")]
DS_OUT main(HS_COUT pc, float2 dloc : SV_DomainLocation, OutputPatch<DS_IN, 2> op)
{
   DS_OUT o;
   /* SV_DomainLocation 的 x 是线上位置、y 是线的位置，都归一到 0～1：密度 4 时第 i 条
    * 线在 y = i/4（规范 11.6：密度 2 的两条线在 V=0 与 V=0.5，V=1 处不生成线）。 */
   const float x = 4.0f + 56.0f * dloc.x;
   const float y = 8.5f + 48.0f * dloc.y;

   o.pos = float4(x / 32.0f - 1.0f, 1.0f - y / 32.0f, 0.0f, 1.0f);
   return o;
}
