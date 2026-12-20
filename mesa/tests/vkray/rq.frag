// gpu-win/mesa/tests/vkray/rq.frag：vkray 光线查询组的片元段，一个像素一条光线
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 与 rq.comp 同一份场景、同一条遍历规则、同一种记录；差别只在光线的来源：像素 (i, j) 发
// 第 j*16+i 条光线，起点与计算段第 j*16+i 条相同。像素位置取 gl_FragCoord（像素中心，
// 16×16 的渲染目标上正好是下标加 0.5 的一对浮点数）。轨迹由 rq_quad.vert 盖满整个渲染目标。
//
// 渲染目标的内容不读回、不呈现：片元段只输出一个常量色 RGBA(0.25, 0.5, 0.75, 1)，判定看记录
// 缓冲。屏幕上不绘制任何内容（渲染目标是离屏图像）。
//
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.5）：
//   glslc --target-env=vulkan1.2 -O rq.frag -o rq.frag.spv
//   python ../tools/spv2h.py rq.frag.spv rq_frag_spv.h rq_frag_spv
#version 460
#extension GL_EXT_ray_query : require

#define RQ_GRID 16u
#define RQ_REC 8

layout(set = 0, binding = 0) uniform accelerationStructureEXT g_rtas;
layout(set = 0, binding = 1, std430) buffer Records { uint rec[]; } g_record;

layout(push_constant) uniform RqParams {
   vec3 dir;
   float grid_step;
   float grid_offset;
   float tmin;
   float tmax;
   uint mask;
   uint flags;
   uint record_base;
} pc;

layout(location = 0) out vec4 o_color;

const float k_inst_scale[4] = float[4](1.0, 2.0, 1.0, 0.5);
const float k_inst_tz[4] = float[4](5.0, 6.0, 4.0, 3.0);
const float k_box_z0 = -0.25;

void rq_trace(uint idx, vec3 origin)
{
   rayQueryEXT q;
   rayQueryInitializeEXT(q, g_rtas, pc.flags, pc.mask, origin, pc.tmin, pc.dir, pc.tmax);

   while (rayQueryProceedEXT(q)) {
      if (rayQueryGetIntersectionTypeEXT(q, false) == gl_RayQueryCandidateIntersectionTriangleEXT) {
         rayQueryConfirmIntersectionEXT(q);
      } else {
         const uint inst = rayQueryGetIntersectionInstanceIdEXT(q, false);
         float t = 0.0;
         if (inst < 4u)
            t = k_inst_tz[inst] + k_box_z0 * k_inst_scale[inst];
         if (t >= rayQueryGetRayTMinEXT(q) && t <= rayQueryGetIntersectionTEXT(q, true))
            rayQueryGenerateIntersectionEXT(q, t);
      }
   }

   uint out_rec[RQ_REC] = uint[RQ_REC](0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u);
   const uint status = rayQueryGetIntersectionTypeEXT(q, true);
   if (status == gl_RayQueryCommittedIntersectionTriangleEXT) {
      const vec2 bary = rayQueryGetIntersectionBarycentricsEXT(q, true);
      out_rec[0] = 1u;
      out_rec[1] = rayQueryGetIntersectionInstanceCustomIndexEXT(q, true);
      out_rec[2] = rayQueryGetIntersectionInstanceIdEXT(q, true);
      out_rec[3] = uint(rayQueryGetIntersectionPrimitiveIndexEXT(q, true));
      out_rec[4] = uint(rayQueryGetIntersectionGeometryIndexEXT(q, true));
      out_rec[5] = floatBitsToUint(rayQueryGetIntersectionTEXT(q, true));
      out_rec[6] = floatBitsToUint(bary.x);
      out_rec[7] = floatBitsToUint(bary.y);
   } else if (status == gl_RayQueryCommittedIntersectionGeneratedEXT) {
      out_rec[0] = 2u;
      out_rec[1] = rayQueryGetIntersectionInstanceCustomIndexEXT(q, true);
      out_rec[2] = rayQueryGetIntersectionInstanceIdEXT(q, true);
      out_rec[3] = uint(rayQueryGetIntersectionPrimitiveIndexEXT(q, true));
      out_rec[4] = uint(rayQueryGetIntersectionGeometryIndexEXT(q, true));
      out_rec[5] = floatBitsToUint(rayQueryGetIntersectionTEXT(q, true));
   }

   const uint base = pc.record_base + idx * RQ_REC;
   for (uint k = 0u; k < RQ_REC; k++)
      g_record.rec[base + k] = out_rec[k];
}

void main()
{
   /* 渲染目标就是 16×16；越界的像素属于辅助调用，不写记录 */
   const uint i = uint(gl_FragCoord.x);
   const uint j = uint(gl_FragCoord.y);
   if (i < RQ_GRID && j < RQ_GRID) {
      const uint idx = j * RQ_GRID + i;
      const vec3 origin = vec3((float(i) + pc.grid_offset) * pc.grid_step,
                               (float(j) + pc.grid_offset) * pc.grid_step, 0.0);

      rq_trace(idx, origin);
   }
   o_color = vec4(0.25, 0.5, 0.75, 1.0);
}
