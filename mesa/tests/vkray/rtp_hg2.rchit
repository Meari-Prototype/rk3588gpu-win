// gpu-win/mesa/tests/vkray/rtp_hg2.rchit：vkray 光追管线组命中组 HG2 的最近命中着色器
//
// 记录写 8 个 uint：状态 2（程序化命中）、实例自定义号、实例号、图元号、几何号、asuint(命中 t)、
// 命中种类与着色器记录标签，第 7 个字写 0。命中属性由 rtp_hg2.rint 写入，这里不读。
//
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.5）：
//   glslc --target-env=vulkan1.2 -O rtp_hg2.rchit -o rtp_hg2.rchit.spv
//   python ../tools/spv2h.py rtp_hg2.rchit.spv rtp_hg2_rchit_spv.h rtp_hg2_rchit_spv
#version 460
#extension GL_EXT_ray_tracing : require

#define RTP_REC 8

struct Payload {
   uint rec[RTP_REC];
   uint depth;
};

layout(location = 0) rayPayloadInEXT Payload payload;

/* 相交着色器写入的命中属性：结构必须相同（两个分量，这里不使用） */
hitAttributeEXT vec2 attrib;

layout(shaderRecordEXT, std430) buffer ShaderRecord { uint tag; } sbt;

void main()
{
   uint rec[RTP_REC];
   rec[0] = 2u;
   rec[1] = uint(gl_InstanceCustomIndexEXT);
   rec[2] = uint(gl_InstanceID);
   rec[3] = uint(gl_PrimitiveID);
   rec[4] = uint(gl_GeometryIndexEXT);
   rec[5] = floatBitsToUint(gl_HitTEXT);
   rec[6] = uint(gl_HitKindEXT) | (sbt.tag << 8);
   rec[7] = 0u;

   for (uint k = 0u; k < RTP_REC; k++)
      payload.rec[k] = rec[k];
}
