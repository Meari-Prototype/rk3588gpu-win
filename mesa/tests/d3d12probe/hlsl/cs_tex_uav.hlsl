// -gsh 的 cs_tex_uav：RWTexture2D<uint> 写 4x4 图样，由 ReadFromSubresource 读回。
// 纹理建在 UMA 自定义堆上、带 ALLOW_SIMULTANEOUS_ACCESS，从 COMMON 直接作 UAV 写。
// u0 是类型化 UAV。工作组 4x4x1，派发 1x1x1，每个线程写一个纹素。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
RWTexture2D<uint> tex0 : register(u0, space0);

[numthreads(4, 4, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
   tex0[id.xy] = 0x1000u + id.y * 4u + id.x;
}
