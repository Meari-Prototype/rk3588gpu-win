// 计算着色器：判断这一次流输出是否溢出，把 64 位布尔写进 u0 的第 0 个 8 字节。
// t0 是解析出来的 D3D12_QUERY_DATA_SO_STATISTICS：NumPrimitivesWritten 在前、
// PrimitivesStorageNeeded 在后；t1 是流输出缓冲本身，其中 filled_offset 处的双字是应用
// 自己维护的 BufferFilledSize（GPU 每写一个顶点就加上它的字节数）。
// 溢出条件取两者之一：写入数小于所需数，或已写字节数小于本次绘制应写入的字节数
// （needed_bytes，由调用方按绘制参数算出）。后者是交叉核对：它由另一个硬件单元维护，
// 两者不一致时这一项能查出来。
// 只比较两者的低 32 位：本项的图元数远小于 2^32。溢出写 1，否则写 0；高 32 位写 0。
// 值 1 配 NOT_EQUAL_ZERO 时命令跳过，值 0 时命令执行。
// 偏移 8、12、16、20 处另写上着色器读到的四个输入，供探针读回核对（判定不用）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
RWByteAddressBuffer u : register(u0, space0);
ByteAddressBuffer stats : register(t0, space0);
ByteAddressBuffer so : register(t1, space0);
cbuffer Args : register(b0, space0)
{
   uint filled_offset;
   uint needed_bytes;
};

[numthreads(1, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
   uint written = stats.Load(0);
   uint needed = stats.Load(8);
   uint filled = so.Load(filled_offset);
   uint overflow = (written < needed) || (filled < needed_bytes) ? 1u : 0u;

   u.Store(0, overflow);
   u.Store(4, 0u);
   u.Store(8, filled);
   u.Store(12, needed_bytes);
   u.Store(16, written);
   u.Store(20, needed);
}
