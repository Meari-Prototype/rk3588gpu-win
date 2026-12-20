// -sm6 的 bt3_heap_srv_uav：源缓冲与目的缓冲都取自 ResourceDescriptorHeap，读后写。
// 堆项 1 是源缓冲、堆项 0 是目的缓冲；NonUniformResourceIndex 保留非统一取项的写法。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
[numthreads(16, 1, 1)]
void main(uint3 id : SV_GroupThreadID)
{
   ByteAddressBuffer src = ResourceDescriptorHeap[NonUniformResourceIndex(1u)];
   RWByteAddressBuffer dst = ResourceDescriptorHeap[0];

   dst.Store(id.x * 4u, src.Load(id.x * 4u));
}
