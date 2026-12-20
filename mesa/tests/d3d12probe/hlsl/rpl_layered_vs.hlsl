// -rplayers 的 rpl_layered_256：与 rpl_flat_vs 同一张顶点表，另由顶点段写
// SV_RenderTargetArrayIndex = SV_InstanceID，并把同一个值作属性交给像素段。像素着色器
// 不读 SV_RenderTargetArrayIndex（本驱动拒绝把它作像素输入），按这个属性计数。
// 层号放在输出结构的最后，像素段的输入签名与前两项一一对齐。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct VsOut
{
   float4 pos : SV_Position;
   nointerpolation uint layer : LAYER;
   uint rta : SV_RenderTargetArrayIndex;
};

VsOut main(uint vid : SV_VertexID, uint iid : SV_InstanceID)
{
   const float2 p[6] = {
      float2(-1.0f, 1.0f), float2(1.0f, 1.0f), float2(-1.0f, -1.0f),
      float2(-1.0f, -1.0f), float2(1.0f, 1.0f), float2(1.0f, -1.0f),
   };
   VsOut o;
   o.pos = float4(p[vid], 0.0f, 1.0f);
   o.layer = iid;
   o.rta = iid;
   return o;
}
