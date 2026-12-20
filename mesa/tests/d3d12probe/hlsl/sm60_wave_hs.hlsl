// -sm6 的 sm60_wave_ds 一项的外壳着色器：一个控制点的三角形补丁，三条边与内部的细分因子都
// 是 1，输出拓扑是点，因此每个补丁只有三个角上的域点，每个域点调用一次域着色器。
// 外壳着色器本身不用波操作。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
struct Feed {
   uint v : FEED;
};

struct PatchConst {
   float edge[3] : SV_TessFactor;
   float inside : SV_InsideTessFactor;
};

PatchConst patch_const(InputPatch<Feed, 1> ip)
{
   PatchConst pc;

   (void)ip;
   pc.edge[0] = 1.0f;
   pc.edge[1] = 1.0f;
   pc.edge[2] = 1.0f;
   pc.inside = 1.0f;
   return pc;
}

[domain("tri")]
[partitioning("integer")]
[outputtopology("point")]
[outputcontrolpoints(1)]
[patchconstantfunc("patch_const")]
Feed main(InputPatch<Feed, 1> ip, uint id : SV_OutputControlPointID)
{
   (void)id;
   return ip[0];
}
