// gpu-win/mesa/tests/vkgeom/tess_tesc.tesc：vkgeom 细分组的外壳着色器
//
// 原样传递三个控制点的位置与颜色，由 0 号调用把四个外层与两个内层细分级别写进推常量。
// 推常量与程序里的 tess_pc 一致：outer 是 4 个 float，inner 是 2 个 float，共 32 字节。
// 级别由程序给，所以同一个模块能测 0、0.5、1、64、超过 64 与 NaN。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O tess_tesc.tesc -o tess_tesc.spv
//   python ../tools/spv2h.py tess_tesc.spv tess_tesc_spv.h tess_tesc_spv
#version 450

layout(vertices = 3) out;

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
