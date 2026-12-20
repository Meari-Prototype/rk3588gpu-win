// 无渲染目标的管线保留像素阶段的 UAV 写入与覆盖输入。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
RWTexture2D<uint> outtex : register(u0);

void main(float4 pos : SV_Position, uint coverage : SV_Coverage)
{
   outtex[uint2(pos.xy)] = countbits(coverage);
}
