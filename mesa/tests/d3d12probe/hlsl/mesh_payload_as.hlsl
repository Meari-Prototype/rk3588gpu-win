// 放大着色器：一个组 32 个线程。组线性号 t = SV_GroupID.x + 2 * SV_GroupID.y
// （DispatchMesh(2, 2, 1) 时 t 为 0～3）写进 payload，每组派生 DispatchMesh(2, 1, 1)
// 个网格组。payload 是组共享变量，由 0 号线程写入，组内同步之后全组以同一参数调用
// DispatchMesh（规范要求每组恰好调用一次）。按 as_6_5 编。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-ADV-MESH
//
struct MeshPayload
{
   uint t;
};

groupshared MeshPayload payload;

[numthreads(32, 1, 1)]
void main(in uint tid : SV_GroupIndex, in uint3 gid : SV_GroupID)
{
   if (tid == 0u)
      payload.t = gid.x + 2u * gid.y;
   GroupMemoryBarrierWithGroupSync();
   DispatchMesh(2, 1, 1, payload);
}
