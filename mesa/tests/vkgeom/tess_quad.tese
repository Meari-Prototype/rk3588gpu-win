// gpu-win/mesa/tests/vkgeom/tess_quad.tese：vkgeom 细分组的四边形域着色器
//
// 同一份源码编三次，只有间隔方式不同（间隔是执行模式，只能在编译期定）：
//   glslc --target-env=vulkan1.1 -O tess_quad.tese -o tess_quad.spv
//   glslc --target-env=vulkan1.1 -O -DSPACING_EVEN tess_quad.tese -o tess_quad_even.spv
//   glslc --target-env=vulkan1.1 -O -DSPACING_ODD  tess_quad.tese -o tess_quad_odd.spv
//   python ../tools/spv2h.py tess_quad.spv      tess_quad_spv.h      tess_quad_spv
//   python ../tools/spv2h.py tess_quad_even.spv tess_quad_even_spv.h tess_quad_even_spv
//   python ../tools/spv2h.py tess_quad_odd.spv  tess_quad_odd_spv.h  tess_quad_odd_spv
// 位置按双线性插值取四个控制点（0 左上、1 右上、2 右下、3 左下），颜色取 0 号控制点。
// 三种间隔在级别不是整数时给出的段数不同，点模式（多边形模式 POINT）下能数出顶点列数。
#version 450

#if defined(SPACING_EVEN)
layout(quads, fractional_even_spacing, ccw) in;
#elif defined(SPACING_ODD)
layout(quads, fractional_odd_spacing, ccw) in;
#else
layout(quads, equal_spacing, ccw) in;
#endif

layout(location = 0) in vec3 tc_col[];
layout(location = 0) out vec3 te_col;

void main() {
   vec2 t = gl_TessCoord.xy;
   vec4 a = mix(gl_in[0].gl_Position, gl_in[1].gl_Position, t.x);
   vec4 b = mix(gl_in[3].gl_Position, gl_in[2].gl_Position, t.x);
   gl_Position = mix(a, b, t.y);
   te_col = tc_col[0];
}
