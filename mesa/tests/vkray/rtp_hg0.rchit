// gpu-win/mesa/tests/vkray/rtp_hg0.rchit：vkray 光追管线组命中组 HG0 的最近命中着色器
//
// HG0 是底层结构 0 的几何 0（不透明三角形的命中组）。记录写 8 个 uint：状态 1、实例自定义号、
// 实例号、图元号、几何号、asuint(命中 t)、命中种类与着色器记录里的标签（标签写在 bit 8..15）、
// 第 7 个字。深度为 0 时（主光线第一次命中）沿 +z 从命中点再发一条光线（未命中下标 1、标志 0、
// 掩码 0xff、tmin 0.001、tmax 100，载荷位置 1，深度 1），并调用 0 号可调用着色器，输入为实例
// 自定义号；第 7 个字为 (可调用输出 << 16) | 第二条光线的实例自定义号（未命中为 0xff）。深度不为 0
// 时（第二条光线自己的命中）第 7 个字写 0，不发光线、不调用可调用着色器。
//
// 第二条光线的载荷声明在位置 1，与主光线的载荷分开，主光线的记录因此不会被第二条光线的命中覆盖。
// 接收第二条光线的命中与未命中着色器仍然声明自己在位置 0 的入射载荷：载荷位置在调用方选出要传的
// 变量，被调用的着色器只有一个入射载荷变量，两者不是同一个编号（规范要求入射载荷变量只声明一个）。
//
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.5）：
//   glslc --target-env=vulkan1.2 -O rtp_hg0.rchit -o rtp_hg0.rchit.spv
//   python ../tools/spv2h.py rtp_hg0.rchit.spv rtp_hg0_rchit_spv.h rtp_hg0_rchit_spv
#version 460
#extension GL_EXT_ray_tracing : require

#define RTP_REC 8

struct Payload {
   uint rec[RTP_REC];
   uint depth;
};

layout(location = 0) rayPayloadInEXT Payload payload;
layout(location = 1) rayPayloadEXT Payload second;
/* 可调用数据：输入实例自定义号，输出 2*输入+1 */
layout(location = 1) callableDataEXT uint callable_out;

layout(set = 0, binding = 0) uniform accelerationStructureEXT g_tlas;

/* 着色器记录：前 32 字节是组句柄，其后是应用数据；标签写在的第一个 uint */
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
      for (uint k = 0u; k < RTP_REC; k++)
         second.rec[k] = 0u;
      second.rec[0] = 0xffffffffu;
      second.depth = 1u;

      const vec3 origin = gl_WorldRayOriginEXT + gl_WorldRayDirectionEXT * gl_HitTEXT;
      traceRayEXT(g_tlas, 0u, 0xffu, 0u, 1u, 1u, origin, 0.001, vec3(0.0, 0.0, 1.0), 100.0, 1);

      callable_out = uint(gl_InstanceCustomIndexEXT);
      executeCallableEXT(0u, 1);
      rec[7] = (callable_out << 16) | (second.rec[1] & 0xffffu);
   }

   for (uint k = 0u; k < RTP_REC; k++)
      payload.rec[k] = rec[k];
}
