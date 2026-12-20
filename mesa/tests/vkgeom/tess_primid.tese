// gpu-win/mesa/tests/vkgeom/tess_primid.tese：vkgeom 细分之后图元号两项的域着色器
//
// 位置按重心坐标插值，与 tess_tri.tese 相同；不写颜色：两项的颜色都来自图元号
// （tess-primid-fs 的片元段读 gl_PrimitiveID，tess-primid-gs 的几何段读
// gl_PrimitiveIDIn）。级别 1 时整个补丁就是一个三角形，画出的就是控制点三角形。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O tess_primid.tese -o tess_primid.spv
//   python ../tools/spv2h.py tess_primid.spv tess_primid_spv.h tess_primid_spv
#version 450

layout(triangles, equal_spacing, ccw) in;

void main() {
   vec3 b = gl_TessCoord;
   gl_Position = b.x * gl_in[0].gl_Position + b.y * gl_in[1].gl_Position + b.z * gl_in[2].gl_Position;
}
