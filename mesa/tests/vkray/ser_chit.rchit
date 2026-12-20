// gpu-win/mesa/tests/vkray/ser_chit.rchit：vkray -ser 组 ser_chit 一项的最近命中着色器
//
// 与 rtp_hg0.rchit 相同的前 6 个记录字段，但第二条光线（从命中点沿 +z、未命中下标 1、载荷位置 1）
// 用命中对象追踪：hitObjectTraceRayEXT + hitObjectExecuteShaderEXT。第 7 个字写第二条光线未命中的
// 实例自定义号（未命中 1 写 0xff）；不调用可调用着色器，深度不为 0 时第 7 个字写 0。
//
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.5）：
//   glslangValidator --target-env vulkan1.3 ser_chit.rchit -o ser_chit.rchit.spv
//   python ../tools/spv2h.py ser_chit.rchit.spv ser_chit_rchit_spv.h ser_chit_rchit_spv
#version 460
#extension GL_EXT_ray_tracing : require
#extension GL_EXT_shader_invocation_reorder : require

#define RTP_REC 8

struct Payload {
   uint rec[RTP_REC];
   uint depth;
};

layout(location = 0) rayPayloadInEXT Payload payload;
layout(location = 1) rayPayloadEXT Payload second;

layout(set = 0, binding = 0) uniform accelerationStructureEXT g_tlas;
layout(shaderRecordEXT, std430) buffer ShaderRecord { uint tag; } sbt;

void main()
{
   uint rec[RTP_REC];

   rec[0] = 1u;
   rec[1] = uint(gl_InstanceCustomIndexEXT);
   rec[2] = uint(gl_InstanceID);
   rec[3] = uint(gl_PrimitiveID);
   rec[4] = uint(gl_GeometryIndexEXT);
   rec[5] = floatBitsToUint(gl_HitTEXT);
   rec[6] = uint(gl_HitKindEXT) | (sbt.tag << 8);
   rec[7] = 0u;

   if (payload.depth == 0u) {
      hitObjectEXT ho;
      const vec3 origin = gl_WorldRayOriginEXT + gl_WorldRayDirectionEXT * gl_HitTEXT;

      for (uint k = 0u; k < RTP_REC; k++)
         second.rec[k] = 0u;
      second.rec[0] = 0xffffffffu;
      second.depth = 1u;

      hitObjectTraceRayEXT(ho, g_tlas, 0u, 0xffu, 0u, 1u, 1u, origin, 0.001, vec3(0.0, 0.0, 1.0), 100.0, 1);
      hitObjectExecuteShaderEXT(ho, 1);
      rec[7] = second.rec[1] & 0xffffu;
   }

   for (uint k = 0u; k < RTP_REC; k++)
      payload.rec[k] = rec[k];
}
