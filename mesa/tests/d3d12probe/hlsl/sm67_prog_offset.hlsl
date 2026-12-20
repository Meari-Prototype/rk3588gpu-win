// -sm6 的 sm67_prog_offset：Load 用变量偏移取 16x16、R32_UINT 纹理的 (8, 8)。偏移
// 取自根常量 b0，每轮换一组；base 是这一轮在输出缓冲里的双字下标。纹理的纹素是
// 0x1000 + y * 16 + x。偏移按 4 位有符号数取低位，探针按同一规则算期望。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
Texture2D<uint> t : register(t0, space0);
RWByteAddressBuffer u : register(u0, space0);
cbuffer c : register(b0, space0)
{
   int2 off;
   uint base;
};

[numthreads(1, 1, 1)]
void main()
{
   u.Store(base * 4u, t.Load(int3(8, 8, 0), off));
}
