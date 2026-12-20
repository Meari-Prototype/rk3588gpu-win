// -sm6 的 sm60_wave_gs：几何着色器里的四个波操作。输入是点列表，每个输入点发出一个点，
// 调用号 v = SV_PrimitiveID。四个值在发出顶点之前算出，三处输出与打包的位宽同
// sm60_wave_vs.hlsl。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
RWByteAddressBuffer u0 : register(u0);

struct Feed {
   uint v : FEED;
};

struct WaveOut {
   float4 pos : SV_Position;
   nointerpolation uint4 wave : WAVE;
   nointerpolation uint vid : VID;
};

[maxvertexcount(1)]
void main(point Feed ip[1], uint prim : SV_PrimitiveID, inout PointStream<WaveOut> os)
{
   const uint v = prim;
   const uint c = WaveActiveCountBits(true);
   const uint p = WavePrefixCountBits(true);
   const uint f = WaveReadLaneFirst(v);
   const uint s = WaveActiveSum(v);
   const uint pack = (c & 31u) | ((p & 15u) << 5) | ((f & 15u) << 9) | ((s & 127u) << 13);
   WaveOut o;

   (void)ip;
   u0.Store4(v * 16u, uint4(c, p, f, s));
   o.pos = float4(((float)(v % 4u) + 0.5f) * 0.5f - 1.0f, 1.0f - ((float)(v / 4u) + 0.5f) * 0.5f,
                  (float)pack * (1.0f / 1048576.0f), 1.0f);
   o.wave = uint4(c, p, f, s);
   o.vid = v;
   os.Append(o);
}
