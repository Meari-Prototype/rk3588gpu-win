// gpu-win/mesa/tests/vkgeom/tess_patch.tese：vkgeom 细分组的每补丁输出用例的域着色器
//
// 与 tess_tri.tese 同一套位置插值，颜色取 patch in 的 p_col：这个颜色由外壳着色器
// 从补丁自己的控制点算出并写成每补丁输出，用来判每补丁输出有没有传到域着色器。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O tess_patch.tese -o tess_patch.spv
//   python ../tools/spv2h.py tess_patch.spv tess_patch_spv.h tess_patch_spv
#version 450

layout(triangles, equal_spacing, ccw) in;

layout(location = 0) in vec3 tc_col[];
layout(location = 0) out vec3 te_col;

layout(location = 1) patch in vec3 p_col;

void main() {
   vec3 b = gl_TessCoord;
   gl_Position = b.x * gl_in[0].gl_Position + b.y * gl_in[1].gl_Position + b.z * gl_in[2].gl_Position;
   te_col = p_col;
}
