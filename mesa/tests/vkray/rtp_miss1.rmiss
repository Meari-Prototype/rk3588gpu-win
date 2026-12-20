// gpu-win/mesa/tests/vkray/rtp_miss1.rmiss：vkray 光追管线组的 1 号未命中着色器
//
// 最近命中里发出的第二条光线（未命中下标 1）没有命中时运行：状态 0，第 1 个字写 0xff（没有命中
// 的实例自定义号），其余字段写 0。最近命中据此把第 7 个字的低 16 位写成 0xff。
//
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.5）：
//   glslc --target-env=vulkan1.2 -O rtp_miss1.rmiss -o rtp_miss1.rmiss.spv
//   python ../tools/spv2h.py rtp_miss1.rmiss.spv rtp_miss1_rmiss_spv.h rtp_miss1_rmiss_spv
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
   payload.rec[1] = 0xffu;
}
