// -sm6 的 sm60_wave_vs：顶点着色器里的四个波操作。点列表的第 v 个顶点画在 4x4 渲染目标
// 的像素 (v % 4, v / 4)。四个值 c = WaveActiveCountBits(true)、p = WavePrefixCountBits(true)、
// f = WaveReadLaneFirst(v)、s = WaveActiveSum(v) 同时写进三处：
//   - 位置：按位打包后放进 SV_Position.z（像素着色器读回），这一处由算位置的那一段着色器写出；
//   - varying：nointerpolation 的 WAVE 输出，像素着色器写进渲染目标 0；
//   - UAV：u0 原始缓冲的第 v 项（16 字节）。
// 打包的位宽按一次绘制最多 16 个调用定：c 取 5 位（1～16），p 与 f 各 4 位（0～15），
// s 取 7 位（不超过 0+1+…+15 = 120），共 20 位；z = 打包值 / 2^20，在 FP32 中精确表示。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
RWByteAddressBuffer u0 : register(u0);

struct WaveOut {
   float4 pos : SV_Position;
   nointerpolation uint4 wave : WAVE;
   nointerpolation uint vid : VID;
};

WaveOut main(uint v : SV_VertexID)
{
   const uint c = WaveActiveCountBits(true);
   const uint p = WavePrefixCountBits(true);
   const uint f = WaveReadLaneFirst(v);
   const uint s = WaveActiveSum(v);
   const uint pack = (c & 31u) | ((p & 15u) << 5) | ((f & 15u) << 9) | ((s & 127u) << 13);
   WaveOut o;

   u0.Store4(v * 16u, uint4(c, p, f, s));
   o.pos = float4(((float)(v % 4u) + 0.5f) * 0.5f - 1.0f, 1.0f - ((float)(v / 4u) + 0.5f) * 0.5f,
                  (float)pack * (1.0f / 1048576.0f), 1.0f);
   o.wave = uint4(c, p, f, s);
   o.vid = v;
   return o;
}
