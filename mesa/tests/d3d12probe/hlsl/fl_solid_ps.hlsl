// 像素着色器：输出不透明白色。强制采样数 1 配多重采样目标的子测试按红色分量
// 判断某个采样有没有被写：写着是 1.0，未写停在清除值 0.0。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
float4 main() : SV_Target
{
   return float4(1.0f, 1.0f, 1.0f, 1.0f);
}
