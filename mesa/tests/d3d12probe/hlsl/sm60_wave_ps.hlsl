// -sm6 的 sm60_wave_ps：sm60_wave_vs、sm60_wave_ds 与 sm60_wave_gs 三项共用的像素着色器。
// 渲染目标 0 写 varying 带来的四个波操作结果 (c, p, f, s)；渲染目标 1 的 x 写从
// SV_Position.z 解出的打包值（来自算位置的那一段），y 写 varying 带来的调用号 v。
// 打包的位宽与 z 的比例见 sm60_wave_vs.hlsl。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
struct WaveOut {
   float4 pos : SV_Position;
   nointerpolation uint4 wave : WAVE;
   nointerpolation uint vid : VID;
};

struct Targets {
   uint4 wave : SV_Target0;
   uint4 pos : SV_Target1;
};

Targets main(WaveOut i)
{
   Targets o;

   o.wave = i.wave;
   o.pos = uint4((uint)(i.pos.z * 1048576.0f + 0.5f), i.vid, 0u, 0u);
   return o;
}
