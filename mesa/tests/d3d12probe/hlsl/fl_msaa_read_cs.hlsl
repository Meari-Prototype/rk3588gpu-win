// 计算着色器：按采样读出 4 倍采样纹理的 4 个采样，每个采样写一位（红色分量大于
// 0.5 记 1）。4 倍采样的资源只能经着色器按采样读，D3D12 的拷贝取不出单个采样。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
Texture2DMS<float4> src : register(t0);
RWTexture2D<uint> dst : register(u0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
   uint bits = 0u;
   [unroll]
   for (uint s = 0u; s < 4u; s++) {
      if (src.Load(int2(id.xy), s).r > 0.5f) {
         bits |= 1u << s;
      }
   }
   dst[id.xy] = bits;
}
