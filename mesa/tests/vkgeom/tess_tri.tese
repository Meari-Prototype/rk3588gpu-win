// gpu-win/mesa/tests/vkgeom/tess_tri.tese：vkgeom 细分组的三角形域着色器
//
// 位置按重心坐标插值：gl_TessCoord.x 对 0 号控制点、.y 对 1 号、.z 对 2 号。
// 颜色取 0 号控制点，同一个补丁里恒定，所以三角形内部是纯色，可以逐像素比对。
// 等距间隔（equal_spacing）：级别 n 的三角形域有 (n+1)(n+2)/2 个顶点。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O tess_tri.tese -o tess_tri.spv
//   python ../tools/spv2h.py tess_tri.spv tess_tri_spv.h tess_tri_spv
#version 450

layout(triangles, equal_spacing, ccw) in;

layout(location = 0) in vec3 tc_col[];
layout(location = 0) out vec3 te_col;

void main() {
   vec3 b = gl_TessCoord;
   gl_Position = b.x * gl_in[0].gl_Position + b.y * gl_in[1].gl_Position + b.z * gl_in[2].gl_Position;
   te_col = tc_col[0];
}
