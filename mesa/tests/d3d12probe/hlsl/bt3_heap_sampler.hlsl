// -sm6 的 bt3_heap_sampler：纹理取自 ResourceDescriptorHeap，采样器取自
// SamplerDescriptorHeap，点采样后写进取自 ResourceDescriptorHeap 的 UAV。
// 线程 0 采 2×2 纹理的左上纹素，写进目的缓冲的起点。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
[numthreads(16, 1, 1)]
void main(uint3 id : SV_GroupThreadID)
{
   if (id.x != 0u)
      return;

   Texture2D<float4> tex = ResourceDescriptorHeap[1];
   SamplerState samp = SamplerDescriptorHeap[0];
   RWByteAddressBuffer dst = ResourceDescriptorHeap[0];
   float4 c = tex.SampleLevel(samp, float2(0.25f, 0.25f), 0.0f);

   dst.Store<float4>(0u, c);
}
