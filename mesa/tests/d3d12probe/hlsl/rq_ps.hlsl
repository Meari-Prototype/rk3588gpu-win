// -rq 组像素阶段的射线查询：一个像素一条光线，画进 16×16 的离屏渲染目标。
//
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：D12-TEST-P12X
//
// 像素坐标 (i, j) 的第 j*16+i 条光线与计算阶段同一条：起点按同一网格、方向取自根
// 常量。记录写进 UAV（像素着色器里的可读写缓冲），渲染目标本身输出常量色，探针不比对
// 它的内容，只用它让像素段跑起来。加速结构从描述符表的 t0 取。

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

struct PsIn {
   float4 pos : SV_Position;
};

float4 main(PsIn input) : SV_Target
{
   const uint2 p = uint2(input.pos.xy);

   /* 渲染目标就是 16×16；超出网格的像素不写记录 */
   if (p.x < RQ_GRID && p.y < RQ_GRID) {
      const uint idx = p.y * RQ_GRID + p.x;
      const float3 origin = float3((p.x + g_ray.offset) * g_ray.step, (p.y + g_ray.offset) * g_ray.step, 0.0f);

      rq_trace(idx, origin);
   }
   return float4(0.25f, 0.5f, 0.75f, 1.0f);
}
