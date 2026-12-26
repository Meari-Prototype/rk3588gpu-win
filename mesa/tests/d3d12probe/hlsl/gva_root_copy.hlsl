// 计算着色器：-gva 组的 gva_high 用它核高地址上的根 SRV 与根 UAV。根 SRV t0 指向地址
// 最高的那块堆偏移 0 处的缓冲 A，根 UAV u0 指向同一块堆末尾前 64 KiB 处的缓冲 B；
// 每个线程读 A 的一个双字，按 (v ^ 0xA5A5A5A5) + 线程号 变换后写进 B 的同一位置。
// 根描述符里没有格式，只能用原始视图（与 pred_value_cs 相同）。
// 一组 64 个线程；64 KiB 的缓冲是 16384 个双字，派发 256 组。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-MEM-GVA
//
ByteAddressBuffer src : register(t0, space0);
RWByteAddressBuffer dst : register(u0, space0);

[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
   const uint off = id.x * 4;
   const uint v = src.Load(off);
   dst.Store(off, (v ^ 0xA5A5A5A5u) + id.x);
}
