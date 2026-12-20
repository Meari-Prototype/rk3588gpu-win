// fxc: /T gs_5_0 /E main
// 覆盖两类原子返回值从主几何段到光栅段的转交。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
RWByteAddressBuffer g_bytes : register(u1);
RWStructuredBuffer<uint> g_counter : register(u2);

struct GSOut
{
   float4 position : SV_Position;
   nointerpolation uint added : TEXCOORD0;
   nointerpolation uint counter : TEXCOORD1;
};

[maxvertexcount(3)]
void main(triangle float4 input[3] : SV_Position,
          inout TriangleStream<GSOut> output)
{
   uint added;
   uint counter;

   g_bytes.InterlockedAdd(0, 1, added);
   counter = g_counter.IncrementCounter();

   [unroll]
   for (uint i = 0; i < 3; ++i)
   {
      GSOut o;
      o.position = input[i];
      o.added = added;
      o.counter = counter;
      output.Append(o);
   }
   output.RestartStrip();
}
