// 平铺资源层级 2 的读回、过滤跨块与驻留反馈着色器：经根常量 mode 复用四个路径。
// mode 0：普通 Load（读映射块与 NULL 块）；mode 1：普通 SampleLevel（跨 NULL 块双线性过滤）；
// mode 2：带反馈的 SampleLevel(..., out status)；mode 3：带反馈的 Load(..., out status)。
// t0 是被测纹理 SRV，s0 是采样器，u0 是输出原始 UAV，b0 是四个双字的根常量。工作组 1x1x1。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
Texture2D<float4> tex0 : register(t0, space0);
SamplerState samp0 : register(s0, space0);
RWByteAddressBuffer outbuf : register(u0, space0);

cbuffer params : register(b0, space0)
{
   uint mode;
   uint out_off;
   float coord_x;
   float coord_y;
};

[numthreads(1, 1, 1)]
void main()
{
   float4 val = float4(0.0f, 0.0f, 0.0f, 0.0f);
   uint mapped = 0u;

   if (mode == 0u) {
      val = tex0.Load(int3((int)coord_x, (int)coord_y, 0));
      mapped = 1u;
   } else if (mode == 1u) {
      val = tex0.SampleLevel(samp0, float2(coord_x, coord_y), 0.0f);
      mapped = 1u;
   } else if (mode == 2u) {
      uint st = 0u;
      val = tex0.SampleLevel(samp0, float2(coord_x, coord_y), 0.0f, int2(0, 0), st);
      mapped = CheckAccessFullyMapped(st) ? 1u : 0u;
   } else {
      uint st = 0u;
      val = tex0.Load(int3((int)coord_x, (int)coord_y, 0), int2(0, 0), st);
      mapped = CheckAccessFullyMapped(st) ? 1u : 0u;
   }

   outbuf.Store(out_off + 0u, asuint(val.x));
   outbuf.Store(out_off + 4u, asuint(val.y));
   outbuf.Store(out_off + 8u, asuint(val.z));
   outbuf.Store(out_off + 12u, asuint(val.w));
   outbuf.Store(out_off + 16u, mapped);
}
