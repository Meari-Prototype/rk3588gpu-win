// 顶点着色器：POSITION 逐顶点，OFFSET 逐实例，另读 SV_VertexID 与 SV_InstanceID。
// 两个系统值都不含起始值（D3D11.3 功能规范 8.16 与 8.18：VertexID 与 InstanceID 都从 0
// 起），StartVertexLocation 与 StartInstanceLocation 只经取到的顶点与实例数据体现，
// 因此这里同时把 OFFSET 加到位置上。两个系统值除以 64 之后以常量插值输出，像素着色器
// 原样写进 R8G8B8A8_UNORM 渲染目标：顶点号 5～10 落在 20～40，实例号 0 落在 0。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct VSInput
{
   float3 pos : POSITION;
   float2 offset : OFFSET;
};

struct VSOutput
{
   float4 pos : SV_Position;
   nointerpolation float2 ids : IDS;
};

VSOutput main(VSInput input, uint vid : SV_VertexID, uint iid : SV_InstanceID)
{
   VSOutput output;
   output.pos = float4(input.pos.xy + input.offset, input.pos.z, 1.0f);
   output.ids = float2((float)vid / 64.0f, (float)iid / 64.0f);
   return output;
}
