// gpu-win/mesa/tests/vkray/rtp_miss0.rmiss：vkray 光追管线组的 0 号未命中着色器
//
// 主光线（未命中下标 0）没有命中时运行，记录 8 个 uint 全写 0。深度字段不动。
//
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.5）：
//   glslc --target-env=vulkan1.2 -O rtp_miss0.rmiss -o rtp_miss0.rmiss.spv
//   python ../tools/spv2h.py rtp_miss0.rmiss.spv rtp_miss0_rmiss_spv.h rtp_miss0_rmiss_spv
#version 460
#extension GL_EXT_ray_tracing : require

#define RTP_REC 8

struct Payload {
   uint rec[RTP_REC];
   uint depth;
};

layout(location = 0) rayPayloadInEXT Payload payload;

void main()
{
   for (uint k = 0u; k < RTP_REC; k++)
      payload.rec[k] = 0u;
}
