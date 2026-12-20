// fxc: /T ps_5_0 /E main
// SV_Coverage 输入：dcl_input vCoverage，读覆盖掩码的位数。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
float4 main(float4 p : SV_Position, uint cov : SV_Coverage) : SV_Target
{
    float v = (float)countbits(cov);
    return float4(v, p.z, p.w, 1);
}
