// gpu-win/mesa/tests/vkray/rtp_hg0_flat.rchit：vkray 光追管线组单体管线的最近命中着色器
//
// 与 rtp_hg0.rchit 写同样的前 7 个字，但第 7 个字一律写 0：不再沿 +z 发第二条光线、不调用可调用
// 着色器。单体变体用它取代 HG0，管线里因此没有光线之间的调用，判据只覆盖主光线的一条记录。
//
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.5）：
//   glslc --target-env=vulkan1.2 -O rtp_hg0_flat.rchit -o rtp_hg0_flat.rchit.spv
//   python ../tools/spv2h.py rtp_hg0_flat.rchit.spv rtp_hg0_flat_rchit_spv.h rtp_hg0_flat_rchit_spv
#version 460
#extension GL_EXT_ray_tracing : require

#define RTP_REC 8

struct Payload {
   uint rec[RTP_REC];
   uint depth;
};

layout(location = 0) rayPayloadInEXT Payload payload;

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

   for (uint k = 0u; k < RTP_REC; k++)
      payload.rec[k] = rec[k];
}
