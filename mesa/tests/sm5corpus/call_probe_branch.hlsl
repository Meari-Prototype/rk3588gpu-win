// fxc: /T ps_5_0 /E sm5_call
// 与探针 sm5_call 同一份 HLSL。fxc 对 [call] 给 warning X3554 并内联，编出来是
// if_nz 里写全输出再 ret、if 之后再写一遍输出的分支；输出的 x 分量是 SV_Position.x * 2。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
[call]
float4 sm5_helper(float4 v) { return float4(v.x * 2.0f, v.y, 0.0f, 1.0f); }
float4 sm5_call(float4 p : SV_Position) : SV_Target {
  if (p.x < 32.0f) { return sm5_helper(float4(p.x, 1.0f, 0.0f, 0.0f)); }
  return sm5_helper(float4(p.x, 2.0f, 0.0f, 0.0f));
}
