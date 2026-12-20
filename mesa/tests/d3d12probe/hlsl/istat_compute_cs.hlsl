// 计算着色器：把根签名的两个 32 位根常量写进 u0 指向的缓冲的开头。命令签名把每条
// 命令的 UAV 地址与两个常量放在参数缓冲里，因此四条命令各写自己的一段。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
RWByteAddressBuffer out_buf : register(u0, space0);
cbuffer Vals : register(b0, space0)
{
   uint2 vals;
};

[numthreads(1, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
   out_buf.Store2(0, vals);
}
