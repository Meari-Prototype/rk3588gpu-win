// gpu-win/mesa/tests/vkgeom/tess_tesc32.tesc：vkgeom 细分组 32 控制点补丁的外壳着色器
//
// 输出补丁是 32 个控制点，配合 patchControlPoints = 32 的管线用：每个调用原样传递自己那个
// 控制点，由 0 号调用把四个外层与两个内层细分级别写进推常量。32 是规范要求的
// maxTessellationPatchSize 下限，所以只要设备报 tessellationShader 就能测。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O tess_tesc32.tesc -o tess_tesc32.spv
//   python ../tools/spv2h.py tess_tesc32.spv tess_tesc32_spv.h tess_tesc32_spv
#version 450

layout(vertices = 32) out;

layout(location = 0) in vec3 v_col[];
layout(location = 0) out vec3 tc_col[];

layout(push_constant) uniform PC {
   vec4 outer;
   vec4 inner;
} pc;

void main() {
   tc_col[gl_InvocationID] = v_col[gl_InvocationID];
   gl_out[gl_InvocationID].gl_Position = gl_in[gl_InvocationID].gl_Position;
   if (gl_InvocationID == 0) {
      gl_TessLevelOuter[0] = pc.outer.x;
      gl_TessLevelOuter[1] = pc.outer.y;
      gl_TessLevelOuter[2] = pc.outer.z;
      gl_TessLevelOuter[3] = pc.outer.w;
      gl_TessLevelInner[0] = pc.inner.x;
      gl_TessLevelInner[1] = pc.inner.y;
   }
}
