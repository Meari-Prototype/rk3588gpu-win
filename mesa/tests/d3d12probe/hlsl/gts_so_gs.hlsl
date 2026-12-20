// 几何着色器（gs_6_0）：gts_so_gs 与 gts_so_stats。两个输出流各一个 PointStream 参数
// （dxc 交出的 DXIL 里 OutputStreamMask=3，两处 dx.op.emitStream 的流号分别是 0 与 1），
// 每次调用只往一条流发点：pid 偶数走流 0、奇数走流 1。
// 一次调用只发一条流是保守写法：同一次调用里向两条流各发一个点的形状在电脑上实测也写出
// 两条流（WARP、NVIDIA GeForce RTX 4070 SUPER 与 Intel UHD Graphics 770 上都是 filled=64,32，
// 四个点）。分流之后每个点的归属只由 pid 决定，判定不依赖适配器对一次调用发多条流的处理。
// 两条流的输出各自带 SV_Position：流 0 送去光栅化，流 1 的光栅化不用。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct GTSIn
{
   float4 pos : SV_Position;
};
struct GTSOut0
{
   float4 pos : SV_Position;
   float4 data0 : TEXCOORD0;
};
struct GTSOut1
{
   float4 pos : SV_Position;
   float2 data1 : TEXCOORD1;
};

[maxvertexcount(1)]
void main(point GTSIn vin[1], inout PointStream<GTSOut0> s0, inout PointStream<GTSOut1> s1,
          uint pid : SV_PrimitiveID)
{
   if ((pid & 1u) == 0u) {
      GTSOut0 o;

      o.pos = vin[0].pos;
      o.data0 = float4((float)pid, 1.0f, 2.0f, 3.0f);
      s0.Append(o);
   } else {
      GTSOut1 o;

      o.pos = vin[0].pos;
      o.data1 = float2(10.0f * (float)pid, 10.0f * (float)pid + 1.0f);
      s1.Append(o);
   }
}
