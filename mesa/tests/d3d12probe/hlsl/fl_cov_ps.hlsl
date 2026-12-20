// 像素着色器：把 SV_Coverage 里置位的采样个数写到 R32_UINT 渲染目标。
// 与目标无关的光栅化的子测试用它看出每种强制采样数下光栅化了几个采样。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
uint main(uint cov : SV_Coverage) : SV_Target
{
   return countbits(cov);
}
