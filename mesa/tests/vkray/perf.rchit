// gpu-win/mesa/tests/vkray/perf.rchit：vkray -perf 遍历用例的最近命中着色器
//
// 场景与光线见 perf.rgen。命中时写一条记录：状态 1、实例自定义号（gl_InstanceCustomIndexEXT）、图元号
// （gl_PrimitiveID）、asuint(命中距离)（gl_HitTEXT）；记录按像素线性号 y·1280 + x 排布，本着色器用
// gl_LaunchIDEXT 取自己的那一条。载荷写状态 1 与命中距离（散射光线据此判主光线是否命中）。
//
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.5）：
//   glslc --target-env=vulkan1.2 -O perf.rchit -o perf.rchit.spv
//   python ../tools/spv2h.py perf.rchit.spv perf_rchit_spv.h perf_rchit_spv
#version 460
#extension GL_EXT_ray_tracing : require

#define PERF_W 1280
#define PERF_REC 4

struct Payload {
   uint status;
   float t;
};

layout(location = 0) rayPayloadInEXT Payload payload;

layout(set = 0, binding = 1, std430) buffer OutRec { uint rec[]; } g_out;

void main()
{
   const uint base = (gl_LaunchIDEXT.y * uint(PERF_W) + gl_LaunchIDEXT.x) * uint(PERF_REC);

   g_out.rec[base + 0u] = 1u;
   g_out.rec[base + 1u] = uint(gl_InstanceCustomIndexEXT);
   g_out.rec[base + 2u] = uint(gl_PrimitiveID);
   g_out.rec[base + 3u] = floatBitsToUint(gl_HitTEXT);

   payload.status = 1u;
   payload.t = gl_HitTEXT;
}
