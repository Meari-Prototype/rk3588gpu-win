// 域着色器（ds_6_1）：vinst_tess 用。位置按域点对三个控制点加权求和，再按 SV_ViewID
// 把 x 压到一半宽并平移：视图 0 放进左半、视图 1 放进右半。补丁常量的输入签名与
// 外壳段的输出逐项一致（内容不读）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct X12DsIn
{
   float4 pos : POSITION;
};

struct X12HsConst
{
   float edge[3] : SV_TessFactor;
   float inside : SV_InsideTessFactor;
};

struct X12DsOut
{
   float4 pos : SV_Position;
};

[domain("tri")]
X12DsOut main(X12HsConst pc, float3 dloc : SV_DomainLocation, OutputPatch<X12DsIn, 3> op,
              uint vid : SV_ViewID)
{
   const float offset = (vid == 0u) ? -0.5f : 0.5f;
   const float4 p = dloc.x * op[0].pos + dloc.y * op[1].pos + dloc.z * op[2].pos;
   X12DsOut o;

   o.pos = float4(p.x * 0.5f + offset, p.y, p.z, p.w);
   return o;
}
