// gpu-win/mesa/tests/vkgeom/tess_tesc_patch.tesc：vkgeom 细分组的每补丁输出用例的外壳着色器
//
// 与 tess_tesc.tesc 的差别：细分级别与颜色都不从推常量来，而是由 0 号调用从补丁自己的
// 控制点算出来，再写成 patch out。程序据此判"每个补丁的级别与颜色各自生效"。
// 级别取 0 号控制点的 NDC x：小于 -0.5 的补丁（画布左三分之一）级别 0，不产生图元；
// 其余补丁级别 4。颜色取 0 号控制点的输入颜色，所以每个补丁画成自己的颜色。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O tess_tesc_patch.tesc -o tess_tesc_patch.spv
//   python ../tools/spv2h.py tess_tesc_patch.spv tess_tesc_patch_spv.h tess_tesc_patch_spv
#version 450

layout(vertices = 3) out;

layout(location = 0) in vec3 v_col[];
layout(location = 0) out vec3 tc_col[];

layout(location = 1) patch out vec3 p_col;

void main() {
   tc_col[gl_InvocationID] = v_col[gl_InvocationID];
   gl_out[gl_InvocationID].gl_Position = gl_in[gl_InvocationID].gl_Position;
   if (gl_InvocationID == 0) {
      p_col = v_col[0];
      const float level = gl_in[0].gl_Position.x < -0.5 ? 0.0 : 4.0;
      gl_TessLevelOuter[0] = level;
      gl_TessLevelOuter[1] = level;
      gl_TessLevelOuter[2] = level;
      gl_TessLevelOuter[3] = level;
      gl_TessLevelInner[0] = level;
      gl_TessLevelInner[1] = level;
   }
}
