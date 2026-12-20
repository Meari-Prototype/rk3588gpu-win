// 结构化 UAV，RWStructuredBuffer<uint>（步长 4 字节），register(u0, space0)。工作组 1×1×1。
// 配对根签名时按描述符表里的结构化 UAV 使用。写出的内容与 cs_table_typed 相同：
// 最高只到核心级的适配器不支持类型化缓冲视图，d3d12probe 的 -compute 组在那里用这一份。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
RWStructuredBuffer<uint> buf : register(u0, space0);

[numthreads(1, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
   buf[id.x] = id.x + 1u;
}
