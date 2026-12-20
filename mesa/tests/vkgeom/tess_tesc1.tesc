// gpu-win/mesa/tests/vkgeom/tess_tesc1.tesc：vkgeom 细分组单控制点补丁的外壳着色器
//
// 输出补丁是 1 个控制点，配合 patchControlPoints = 1 的管线用：原样传递控制点，由 0 号调用
// 把四个外层与两个内层细分级别写进推常量。域着色器用 tess_fixed.tese，它不读控制点，
// 所以控制点数只影响这一段运行几次、输出补丁多大。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O tess_tesc1.tesc -o tess_tesc1.spv
//   python ../tools/spv2h.py tess_tesc1.spv tess_tesc1_spv.h tess_tesc1_spv
#version 450

layout(vertices = 1) out;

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
