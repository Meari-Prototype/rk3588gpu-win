// 死循环计算着色器：工作循环 bound 次，每次按 i & mask 取下标、对该元素做一次读改写。
// 根常量 b0 的两个双字是 bound 与 mask，根 UAV u0 是 RWStructuredBuffer<uint>（步长 4 字节）。
// 下标由循环变量算出、事先未知，因此每次读改写都依赖上一次的内存内容，编译器不能把循环
// 归纳成闭式或删掉；绑定的缓冲只需容纳 mask + 1 个元素（探针用 4 字节、mask 为 0）。
// 板上 bound = 0xFFFFFFFF，派发后 GPU 不会自己结束，靠内核的作业超时复位整卡；
// -dry 时探针给 bound = 4096，用作返回值的对照（u[0] 经同一条 1664525 / 1013904223 的
// 线性同余式迭代 4096 次）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PCS
//
cbuffer Params : register(b0)
{
   uint bound;
   uint mask;
};

RWStructuredBuffer<uint> u : register(u0);

[numthreads(1, 1, 1)]
void main()
{
   [loop]
   for (uint i = 0; i < bound; ++i) {
      uint k = i & mask;
      u[k] = u[k] * 1664525u + 1013904223u;
   }
}
