// 用途：向 MinMip 反馈图写入一次 WriteSamplerFeedbackLevel，供 -sfb 的 sfb_write_level
// 核对按级写入。一个线程一项：根常量 b0 的前三个分量是 uv（0 级纹理坐标）与 mip 级；
// 配对纹理在 t0、静态点采样器在 s0，反馈图在 u0。
// 约束：写在离屏资源上，只用于 WARP 与开发板上的自测，不画到屏幕。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//

FeedbackTexture2D<SAMPLER_FEEDBACK_MIN_MIP> g_feedback : register(u0);
Texture2D g_paired : register(t0);
SamplerState g_sampler : register(s0);

cbuffer Args : register(b0)
{
   float2 g_uv;
   float g_level;
   float g_unused;
};

[numthreads(1, 1, 1)]
void main(uint3 tid : SV_DispatchThreadID)
{
   g_feedback.WriteSamplerFeedbackLevel(g_paired, g_sampler, g_uv, g_level);
}
