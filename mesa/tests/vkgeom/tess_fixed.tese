// gpu-win/mesa/tests/vkgeom/tess_fixed.tese：vkgeom 细分组补丁控制点数用例的域着色器
//
// 四边形域、等距间隔，位置与颜色都不看控制点：画布上固定画 (16,16)～(48,48) 的方块。
// 1 个与 32 个控制点的补丁用同一份模块，所以两种补丁的画面对比判据完全相同，
// 区别只在管线、外壳着色器与绘制顶点数。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O tess_fixed.tese -o tess_fixed.spv
//   python ../tools/spv2h.py tess_fixed.spv tess_fixed_spv.h tess_fixed_spv
#version 450

layout(quads, equal_spacing, ccw) in;

layout(location = 0) out vec3 te_col;

void main() {
   vec2 t = gl_TessCoord.xy;
   const vec2 p = vec2(16.0 + 32.0 * t.x, 16.0 + 32.0 * t.y);
   gl_Position = vec4(p.x / 32.0 - 1.0, p.y / 32.0 - 1.0, 0.0, 1.0);
   te_col = vec3(0.824, 0.235, 0.784); /* 品红，与程序里的 MAGENTA_RGBA 一致 */
}
