// fxc: /T cs_5_0 /E main
// AppendStructuredBuffer、ConsumeStructuredBuffer 与 IncrementCounter：
// imm_atomic_alloc 与 imm_atomic_consume。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
AppendStructuredBuffer<uint> app : register(u0);
ConsumeStructuredBuffer<uint> con : register(u1);
RWStructuredBuffer<uint> rw : register(u2);
[numthreads(64, 1, 1)]
void main(uint3 tid : SV_DispatchThreadID)
{
    app.Append(tid.x);
    uint v = con.Consume();
    app.Append(v + 1u);
    rw[tid.x] = rw.IncrementCounter();
}
