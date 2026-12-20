// 读 SV_RenderTargetArrayIndex 的像素着色器：-gfx 的 gfx_reject 第二项与 -gsh 的
// gsh_reject 第一项共用。本驱动不支持渲染目标数组下标作像素输入，在翻译前按输入签名
// 元数据里的系统值名拒绝，回 E_NOTIMPL。不用 SV_InnerCoverage：那条名字不进签名
// 元数据，按名字扫描的白名单查不到它。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
float4 main(uint index : SV_RenderTargetArrayIndex) : SV_Target
{
   float k = (float)index * 0.25f;
   return float4(k, k, k, 1.0f);
}
