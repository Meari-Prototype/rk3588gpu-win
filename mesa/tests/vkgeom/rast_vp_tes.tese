// gpu-win/mesa/tests/vkgeom/rast_vp_tes.tese：域着色器写视口号用例的三角形域着色器
//
// 视口号取补丁号 gl_PrimitiveID：程序只画 1 个补丁、只设 1 个视口，写出的视口号是 0。
// 取补丁号而不写常数 0，是为了让视口号在编译期不是常量：驱动要按号在运行时取视口参数，
// 与 dEQP-VK.draw.*.shader_viewport_index.tessellation_shader_1 的域着色器
// （gl_ViewportIndex = gl_PrimitiveID / 2）是同一种形状。
// 位置按重心坐标插值，颜色取 0 号控制点，同一个补丁里恒定，可以逐像素比对。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O rast_vp_tes.tese -o rast_vp_tes.spv
//   python ../tools/spv2h.py rast_vp_tes.spv rast_vp_tes_spv.h rast_vp_tes_spv
// 域着色器写 gl_ViewportIndex 要这个扩展（Vulkan 的 GLSL 里没有内置的开关，glslc 认这一条）。
#version 450
#extension GL_ARB_shader_viewport_layer_array : require

layout(triangles, equal_spacing, ccw) in;

layout(location = 0) in vec3 tc_col[];
layout(location = 0) out vec3 te_col;

void main() {
   vec3 b = gl_TessCoord;
   gl_ViewportIndex = gl_PrimitiveID;
   gl_Position = b.x * gl_in[0].gl_Position + b.y * gl_in[1].gl_Position + b.z * gl_in[2].gl_Position;
   te_col = tc_col[0];
}
