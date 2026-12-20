// -rq 组计算阶段的射线查询：一个线程一条光线。
//
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：D12-TEST-P12X
//
// 光线起点按线程号排成 16×16 的网格（步长与偏移取自根常量），方向取自根常量，按单位
// 向量使用。场景是 -rtas 组建出的同一组加速结构（见 d3d12probe_rtas.h 的实例表）：
// 0 号实例是两个三角形，1 号实例是同一组三角形的放大，2 号实例是一个 AABB，3 号实例
// 是缩小的一组三角形。
//
// 遍历规则与预期值一一对应：非不透明三角形候选一律提交；程序化候选按 AABB 沿 +z 的
// 进入距离提交，物体空间的 z0 按实例缩放换成世界空间的 t。循环结束后把 8 个 uint 的
// 记录写进 UAV 的第 record_base + idx*8 个元素。
//
// 加速结构有两种取法，同一份源码按 RQ_ROOT_SRV 编两份：不定义时从描述符表的 t0 取
// （SRV 描述符），定义时从根 SRV 的 t2 取。探针把同一个地址两路都试，两份变体的结果
// 应当相同；差别在于运行时交给驱动的是描述符堆还是根描述符。
//
// 工作组是一个线程（派发 16×16×1 个工作组）：WARP 上一个工作组里同时有 256 个线程做
// 光线查询时，同一条光线、同一份记录的遍历结果会随派发变化（同一个命令列表里连做四次
// 相同的派发，四次的分组计数与校验和互不相同；线程数降到 16 后明显减少，降到 1 后
// 稳定），因此本组按一个线程一组派发。光线数与记录数不变，仍是一个线程、像素或顶点
// 一条光线。

#define RQ_GRID 16
#define RQ_REC 8

/* 根常量：一遍光线的参数。与 d3d12probe_rq.h 的 D12P_RQ_PARAMS 逐项对应（10 个双字） */
struct RqParams {
   float3 dir;          /* 光线方向，单位向量 */
   float step;          /* 网格的步长 */
   float offset;        /* 网格的起点偏移（以步长为单位） */
   float tmin;
   float tmax;
   uint mask;           /* 实例掩码 */
   uint flags;          /* 动态光线标志 */
   uint record_base;    /* 本支光线在记录缓冲里的起始元素 */
};

ConstantBuffer<RqParams> g_ray : register(b0);
RWStructuredBuffer<uint> g_record : register(u0);

#if defined(RQ_ROOT_SRV)
RaytracingAccelerationStructure g_rtas : register(t2);
#else
RaytracingAccelerationStructure g_rtas : register(t0);
#endif

/* 场景的实例表：缩放与 z 平移。程序化候选只来自 2 号实例，仍按实例号取，越界时不提交 */
static const float g_inst_scale[4] = { 1.0f, 2.0f, 1.0f, 0.5f };
static const float g_inst_tz[4] = { 5.0f, 6.0f, 4.0f, 3.0f };
/* 场景里那个 AABB 的物体空间 z0 */
static const float RQ_BOX_Z0 = -0.25f;

/* 一条光线：遍历、按规则提交、写 8 个 uint 的记录 */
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
         /* 场景没有 alpha 测试，非不透明三角形一律当不透明 */
         q.CommitNonOpaqueTriangleHit();
      } else {
         /* 程序化图元：只按 AABB 沿 +z 的进入距离提交，提交的 t 必须落在
          * [TMin, CommittedRayT] 内（光线查询的规范要求） */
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
      /* 程序化命中没有重心坐标，两个分量写 0 */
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

[numthreads(1, 1, 1)]
void main(uint3 tid : SV_DispatchThreadID)
{
   const uint idx = tid.y * RQ_GRID + tid.x;
   const float3 origin = float3((tid.x + g_ray.offset) * g_ray.step, (tid.y + g_ray.offset) * g_ray.step, 0.0f);

   rq_trace(idx, origin);
}
