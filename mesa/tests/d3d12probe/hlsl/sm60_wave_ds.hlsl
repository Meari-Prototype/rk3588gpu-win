// -sm6 的 sm60_wave_ds：域着色器里的四个波操作。每个补丁三个角上的域点各调用一次，
// 调用号 v = SV_PrimitiveID * 3 + k，k 由域坐标中等于 1 的分量决定（三角形三个角的域坐标
// 分别是 (1,0,0)、(0,1,0)、(0,0,1)）。四个值、三处输出与打包的位宽同 sm60_wave_vs.hlsl。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
RWByteAddressBuffer u0 : register(u0);

struct Feed {
   uint v : FEED;
};

struct PatchConst {
   float edge[3] : SV_TessFactor;
   float inside : SV_InsideTessFactor;
};

struct WaveOut {
   float4 pos : SV_Position;
   nointerpolation uint4 wave : WAVE;
   nointerpolation uint vid : VID;
};

[domain("tri")]
WaveOut main(PatchConst pc, float3 loc : SV_DomainLocation, uint prim : SV_PrimitiveID,
             const OutputPatch<Feed, 1> op)
{
   const uint k = loc.x > 0.5f ? 0u : (loc.y > 0.5f ? 1u : 2u);
   const uint v = prim * 3u + k;
   const uint c = WaveActiveCountBits(true);
   const uint p = WavePrefixCountBits(true);
   const uint f = WaveReadLaneFirst(v);
   const uint s = WaveActiveSum(v);
   const uint pack = (c & 31u) | ((p & 15u) << 5) | ((f & 15u) << 9) | ((s & 127u) << 13);
   WaveOut o;

   (void)pc;
   (void)op;
   u0.Store4(v * 16u, uint4(c, p, f, s));
   o.pos = float4(((float)(v % 4u) + 0.5f) * 0.5f - 1.0f, 1.0f - ((float)(v / 4u) + 0.5f) * 0.5f,
                  (float)pack * (1.0f / 1048576.0f), 1.0f);
   o.wave = uint4(c, p, f, s);
   o.vid = v;
   return o;
}
