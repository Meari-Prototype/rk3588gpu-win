// gpu-win/mesa/tests/vkray/omm.rmiss：vkray -omm 组的未命中着色器
//
// 记录 8 个 uint 全部保持光线生成写下的 0（第 0 个字写 0xffffffff 表示未命中，光线生成在追踪
// 之后把它改写成状态 0）。
//
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.5）：
//   glslangValidator --target-env vulkan1.3 omm.rmiss -o omm.rmiss.spv
//   python ../tools/spv2h.py omm.rmiss.spv omm_rmiss_spv.h omm_rmiss_spv
#version 460
#extension GL_EXT_ray_tracing : require

#define OMM_REC 8

struct Payload {
   uint rec[OMM_REC];
   uint status;
   uint count;
   uint ray;
};

layout(location = 0) rayPayloadInEXT Payload payload;

void main()
{
   for (uint k = 0u; k < OMM_REC; k++)
      payload.rec[k] = 0u;
   payload.status = 0u;
}
