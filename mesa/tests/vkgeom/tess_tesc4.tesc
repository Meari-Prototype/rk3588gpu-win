// gpu-win/mesa/tests/vkgeom/tess_tesc4.tesc：vkgeom 细分组的四控制点外壳着色器
//
// 与 tess_tesc.tesc 相同，只是输出补丁是 4 个控制点：四边形域与等值线域的补丁有 4 个控制点，
// 外壳着色器的输出补丁不能比它小（否则域着色器读到的是越界的控制点）。
// 三角形域用 tess_tesc.tesc（3 个控制点）。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O tess_tesc4.tesc -o tess_tesc4.spv
//   python ../tools/spv2h.py tess_tesc4.spv tess_tesc4_spv.h tess_tesc4_spv
#version 450

layout(vertices = 4) out;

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
