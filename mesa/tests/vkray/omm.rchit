// gpu-win/mesa/tests/vkray/omm.rchit：vkray -omm 组的最近命中着色器
//
// 记录第 1 个字写几何号、第 2 个写图元号、第 5 个写 asuint(命中 t)、第 6 个写命中种类；第 0 个字
// （状态）置 1，第 3（光线序号）、4（任意命中次数）、7 个字由光线生成在追踪之后补。
//
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.5）：
//   glslangValidator --target-env vulkan1.3 omm.rchit -o omm.rchit.spv
//   python ../tools/spv2h.py omm.rchit.spv omm_rchit_spv.h omm_rchit_spv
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
   payload.status = 1u;
   payload.rec[1] = uint(gl_GeometryIndexEXT);
   payload.rec[2] = uint(gl_PrimitiveID);
   payload.rec[5] = floatBitsToUint(gl_HitTEXT);
   payload.rec[6] = uint(gl_HitKindEXT);
}
