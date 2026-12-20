// gpu-win/mesa/tests/vkray/perf.rmiss：vkray -perf 遍历用例的未命中着色器
//
// 场景与光线见 perf.rgen。没有命中时写一条未命中记录：状态 0、实例自定义号 0、图元号 0、t 0；
// 记录按像素线性号 y·1280 + x 排布。载荷写状态 0 与 t 0。
//
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.5）：
//   glslc --target-env=vulkan1.2 -O perf.rmiss -o perf.rmiss.spv
//   python ../tools/spv2h.py perf.rmiss.spv perf_rmiss_spv.h perf_rmiss_spv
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

   for (uint k = 0u; k < uint(PERF_REC); k++)
      g_out.rec[base + k] = 0u;

   payload.status = 0u;
   payload.t = 0.0;
}
