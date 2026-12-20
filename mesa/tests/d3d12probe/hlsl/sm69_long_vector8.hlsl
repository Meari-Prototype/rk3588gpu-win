// -sm6 的 sm69_long_vector8：每线程取一个八分量向量，逐元素乘 2 加 1 后写回。
// 两个线程，共十六个元素；输入的第 k 个元素是 k*0.5 - 1。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
RWByteAddressBuffer o : register(u0, space0);
ByteAddressBuffer i : register(t0, space0);

[numthreads(2, 1, 1)]
void main(uint3 id : SV_GroupThreadID)
{
   vector<float, 8> a = i.Load<vector<float, 8> >(id.x * 32u);
   vector<float, 8> b = a * 2.0f + 1.0f;

   o.Store<vector<float, 8> >(id.x * 32u, b);
}
