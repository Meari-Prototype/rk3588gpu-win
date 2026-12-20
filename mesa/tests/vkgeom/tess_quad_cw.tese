// gpu-win/mesa/tests/vkgeom/tess_quad_cw.tese：vkgeom 细分组"声明绕向"用例的域着色器
//
// 与 tess_quad.tese 相同（四边形域、等距间隔、按双线性插值取四个控制点），只有声明的
// 绕向不同：这里是 cw，tess_quad.tese 是 ccw。同一补丁、同一管线状态（背面剔除、正面
// 按逆时针判）下两次绘制只差这一项，判"一次画满、一次全剔除"。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O tess_quad_cw.tese -o tess_quad_cw.spv
//   python ../tools/spv2h.py tess_quad_cw.spv tess_quad_cw_spv.h tess_quad_cw_spv
#version 450

layout(quads, equal_spacing, cw) in;

layout(location = 0) in vec3 tc_col[];
layout(location = 0) out vec3 te_col;

void main() {
   vec2 t = gl_TessCoord.xy;
   vec4 a = mix(gl_in[0].gl_Position, gl_in[1].gl_Position, t.x);
   vec4 b = mix(gl_in[3].gl_Position, gl_in[2].gl_Position, t.x);
   gl_Position = mix(a, b, t.y);
   te_col = tc_col[0];
}
