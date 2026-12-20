// fxc: /T cs_5_0 /E main
// 四个线程编号各取一个分量写进结构化缓冲。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
RWStructuredBuffer<uint4> outbuf : register(u0);
[numthreads(8, 4, 2)]
void main(uint3 tid : SV_DispatchThreadID, uint3 gid : SV_GroupID,
          uint3 gtid : SV_GroupThreadID, uint flat : SV_GroupIndex)
{
    outbuf[tid.x] = uint4(tid.x, gid.x, gtid.x, flat);
}
