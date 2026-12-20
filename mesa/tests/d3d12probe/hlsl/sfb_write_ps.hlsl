// 用途：在 64×64 的离屏渲染目标上画全屏四边形，像素着色器按像素坐标对 256×256 的
// 配对纹理写一次 WriteSamplerFeedback（缩小 4 倍，取到 mip 2），供 -sfb 的 sfb_write_ps 核对。
// 约束：只画离屏纹理，不开窗口、不画到屏幕；采样器是边缘钳位的点采样。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//

FeedbackTexture2D<SAMPLER_FEEDBACK_MIN_MIP> g_feedback : register(u0);
Texture2D g_paired : register(t0);
SamplerState g_sampler : register(s0);

float4 main(float4 pos : SV_Position) : SV_Target
{
   float2 uv = pos.xy * float2(1.0 / 64.0, 1.0 / 64.0);

   g_feedback.WriteSamplerFeedback(g_paired, g_sampler, uv);
   return float4(0.0, 0.0, 0.0, 1.0);
}
