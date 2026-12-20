// -rq 组顶点阶段的射线查询：256 个点，每个顶点一条光线。
//
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：D12-TEST-P12X
//
// 顶点号 vid 的第 vid 条光线与计算阶段同一条：i = vid%16、j = vid/16，起点按同一网格、
// 方向取自根常量。记录写进 UAV 的第二半（record_base 由探针给出），与计算、像素两支
// 分开，三支可以各跑各的。加速结构从描述符表的 t0 取：顶点段经根 SRV 读取加速结构时
// WARP 会把设备移除（记录 step=map 的 hr 为 0x887a0005），因此不用根 SRV 读法。
//
// 输出的位置把 256 个点摆进 16×16 的视口，光栅化照常发生；探针不比对这个渲染目标，
// 只看顶点段写出的记录。

#define RQ_GRID 16
#define RQ_REC 8

struct RqParams {
   float3 dir;
   float step;
   float offset;
   float tmin;
   float tmax;
   uint mask;
   uint flags;
   uint record_base;
};

ConstantBuffer<RqParams> g_ray : register(b0);
RWStructuredBuffer<uint> g_record : register(u0);
RaytracingAccelerationStructure g_rtas : register(t0);

/* 场景的实例表：缩放与 z 平移，与计算阶段同一份 */
static const float g_inst_scale[4] = { 1.0f, 2.0f, 1.0f, 0.5f };
static const float g_inst_tz[4] = { 5.0f, 6.0f, 4.0f, 3.0f };
static const float RQ_BOX_Z0 = -0.25f;

void rq_trace(uint idx, float3 origin)
{
   RayDesc ray;
   ray.Origin = origin;
   ray.Direction = g_ray.dir;
   ray.TMin = g_ray.tmin;
   ray.TMax = g_ray.tmax;

   RayQuery<RAY_FLAG_NONE> q;
   q.TraceRayInline(g_rtas, g_ray.flags, g_ray.mask, ray);
   while (q.Proceed()) {
      if (q.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE) {
         q.CommitNonOpaqueTriangleHit();
      } else {
         const uint inst = q.CandidateInstanceIndex();
         float t = 0.0f;
         if (inst < 4u)
            t = g_inst_tz[inst] + RQ_BOX_Z0 * g_inst_scale[inst];
         if (t >= q.RayTMin() && t <= q.CommittedRayT())
            q.CommitProceduralPrimitiveHit(t);
      }
   }

   uint rec[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
   const uint status = q.CommittedStatus();
   if (status == COMMITTED_TRIANGLE_HIT) {
      const float2 bary = q.CommittedTriangleBarycentrics();
      rec[0] = 1u;
      rec[1] = q.CommittedInstanceID();
      rec[2] = q.CommittedInstanceIndex();
      rec[3] = q.CommittedPrimitiveIndex();
      rec[4] = q.CommittedGeometryIndex();
      rec[5] = asuint(q.CommittedRayT());
      rec[6] = asuint(bary.x);
      rec[7] = asuint(bary.y);
   } else if (status == COMMITTED_PROCEDURAL_PRIMITIVE_HIT) {
      rec[0] = 2u;
      rec[1] = q.CommittedInstanceID();
      rec[2] = q.CommittedInstanceIndex();
      rec[3] = q.CommittedPrimitiveIndex();
      rec[4] = q.CommittedGeometryIndex();
      rec[5] = asuint(q.CommittedRayT());
   }

   const uint base = g_ray.record_base + idx * RQ_REC;
   for (uint k = 0; k < RQ_REC; k++)
      g_record[base + k] = rec[k];
}

struct VsOut {
   float4 pos : SV_Position;
};

VsOut main(uint vid : SV_VertexID)
{
   const uint i = vid % RQ_GRID;
   const uint j = vid / RQ_GRID;
   const float3 origin = float3((i + g_ray.offset) * g_ray.step, (j + g_ray.offset) * g_ray.step, 0.0f);

   rq_trace(j * RQ_GRID + i, origin);

   VsOut o;
   o.pos = float4(((float)i + 0.5f) / RQ_GRID * 2.0f - 1.0f, ((float)j + 0.5f) / RQ_GRID * 2.0f - 1.0f, 0.0f, 1.0f);
   return o;
}
