// fxc: /T cs_5_0 /E main
// RWByteAddressBuffer 的读改写：ld_raw 与 store_raw。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
RWByteAddressBuffer raw : register(u0);
[numthreads(64, 1, 1)]
void main(uint3 tid : SV_DispatchThreadID)
{
    uint v = raw.Load(tid.x * 4);
    raw.Store(tid.x * 4, v + 1);
}
