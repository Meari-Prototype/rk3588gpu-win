// fxc: /T cs_5_0 /E main
// numthreads(1024,1,1)：线程组声明取每维上限。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
RWStructuredBuffer<uint> outbuf : register(u0);
[numthreads(1024, 1, 1)]
void main(uint3 tid : SV_DispatchThreadID)
{
    outbuf[tid.x] = tid.x;
}
