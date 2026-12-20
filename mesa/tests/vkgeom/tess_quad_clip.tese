// gpu-win/mesa/tests/vkgeom/tess_quad_clip.tese：只有域着色器写裁剪距离的四边形域着色器
//
// 位置与颜色的算法同 tess_quad.tese（等距间隔、ccw）。另把 NDC 的 x 写进 0 号裁剪距离：
// 补丁在 x < 0 的一半被裁掉。顶点着色器 tess_vs.vert 不写裁剪距离，所以片元阶段判裁剪
// 用的个数只能取自域着色器；驱动取错阶段时个数是 0，左半幅不被裁掉。
// 位置是控制点的双线性插值，补丁是平行四边形时 x 在补丁内是线性的，裁剪线正好落在
// x = 0 这条像素边界上。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O tess_quad_clip.tese -o tess_quad_clip.spv
//   python ../tools/spv2h.py tess_quad_clip.spv tess_quad_clip_spv.h tess_quad_clip_spv
// 显式重声明 gl_PerVertex 块：只列 Position 与 ClipDistance。不重声明时 glslc 会另留一个
// gl_CullDistance 成员，数组个数之和可能超过设备的 maxCombinedClipAndCullDistances。
#version 450

layout(quads, equal_spacing, ccw) in;

layout(location = 0) in vec3 tc_col[];
layout(location = 0) out vec3 te_col;

out gl_PerVertex {
   vec4 gl_Position;
   float gl_ClipDistance[1];
};

void main() {
   vec2 t = gl_TessCoord.xy;
   vec4 a = mix(gl_in[0].gl_Position, gl_in[1].gl_Position, t.x);
   vec4 b = mix(gl_in[3].gl_Position, gl_in[2].gl_Position, t.x);
   gl_Position = mix(a, b, t.y);
   gl_ClipDistance[0] = gl_Position.x;
   te_col = tc_col[0];
}
