// -sm6 的 bt3_unpopulated：根签名一张 UAV 表（u0～u3）与一张 CBV 表（b0～b1），
// 只填充 u0 与 b0，其余表项从不写入；着色器只读写这两项。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
RWByteAddressBuffer o : register(u0, space0);
cbuffer C : register(b0, space0)
{
   uint base;
};

[numthreads(16, 1, 1)]
void main(uint3 id : SV_GroupThreadID)
{
   o.Store(id.x * 4u, base + id.x);
}
