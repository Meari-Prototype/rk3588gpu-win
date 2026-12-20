// fxc: /T ps_5_0 /E main
// msad4 与探针 sm5_bits 同一个算式：参考值、两个源字与累计值都由 t = (uint)p.x 算出。
// fxc 先把 source.xy 拼成 4 个 32 位窗口、把参考值复制到 4 个分量，再发一条逐分量的 msad。
// 像素 (0,0) 上 t = 0，结果是 {127, 50, 51, 51}，与探针线程 0 的第 16～19 个字相同。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
uint4 main(float4 p : SV_Position) : SV_Target
{
    uint t = (uint)p.x;
    uint v = t * 0x01010101u + 0x80000001u;
    uint w = (t << 3) ^ 0x0F0F0F0Fu;
    return msad4(v, uint2(w, v ^ 0xA5A5A5A5u), uint4(t, t * 2u, t * 3u, t * 4u));
}
