// fxc: /T ps_5_0 /E main
// [earlydepthstencil]：dcl_globalFlags 带 forceEarlyDepthStencil，配 discard。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
[earlydepthstencil]
float4 main(float4 p : SV_Position) : SV_Target
{
    if (p.x < 0)
        discard;
    return p;
}
