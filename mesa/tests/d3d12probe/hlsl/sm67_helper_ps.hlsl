// -sm6 的 sm67_helper_ps：带 [WaveOpsIncludeHelperLanes] 的像素着色器。只覆盖像素
// (0, 0) 一个点时，波里另有同四元组的三个辅助线程。输出四个 32 位：波内参与的线程数
// （含辅助线程）、辅助线程数、四元组里是否有辅助线程、四元组是否全不是辅助线程。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
[WaveOpsIncludeHelperLanes]
uint4 main(float4 p : SV_Position) : SV_Target
{
   (void)p;
   return uint4(WaveActiveCountBits(true), WaveActiveSum(IsHelperLane() ? 1u : 0u),
                QuadAny(IsHelperLane()) ? 1u : 0u, QuadAll(!IsHelperLane()) ? 1u : 0u);
}
