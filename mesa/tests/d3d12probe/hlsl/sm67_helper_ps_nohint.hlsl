// -sm6 的 sm67_helper_ps_nohint：与 sm67_helper_ps 相同，不带
// [WaveOpsIncludeHelperLanes]。D3D12 的缺省是波操作不计辅助线程，因此这一份的
// 线程数是活动的线程数、辅助线程数是 0。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
uint4 main(float4 p : SV_Position) : SV_Target
{
   (void)p;
   return uint4(WaveActiveCountBits(true), WaveActiveSum(IsHelperLane() ? 1u : 0u),
                QuadAny(IsHelperLane()) ? 1u : 0u, QuadAll(!IsHelperLane()) ? 1u : 0u);
}
