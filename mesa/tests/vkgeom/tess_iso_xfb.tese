// gpu-win/mesa/tests/vkgeom/tess_iso_xfb.tese：vkgeom 细分组加流输出用例的等值线域着色器
//
// 与 tess_iso.tese 同一套位置插值，另把位置写进带流输出装饰的 f_pos：
// 流输出的接口必须声明在管线的最后一个前置阶段（这个管线没有几何段），
// 所以加流输出的用例单独用这份模块，等值线域的画面比对与接几何段用不带装饰的那份。
// 四个控制点是两条线的端点：0、1 是第一段，2、3 是第二段。gl_TessCoord.x 沿线取点，
// .y 选线号。等距间隔，级别 4 的等值线域给出若干条横线，每条 5 个顶点。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O tess_iso_xfb.tese -o tess_iso_xfb.spv
//   python ../tools/spv2h.py tess_iso_xfb.spv tess_iso_xfb_spv.h tess_iso_xfb_spv
#version 450

layout(isolines, equal_spacing, ccw) in;

layout(location = 0) in vec3 tc_col[];
layout(location = 0) out vec3 te_col;
layout(location = 1, xfb_buffer = 0, xfb_offset = 0, xfb_stride = 16) out vec4 f_pos;

void main() {
   vec2 t = gl_TessCoord.xy;
   vec4 a = mix(gl_in[0].gl_Position, gl_in[1].gl_Position, t.x);
   vec4 b = mix(gl_in[2].gl_Position, gl_in[3].gl_Position, t.x);
   gl_Position = mix(a, b, t.y);
   f_pos = gl_Position;
   te_col = tc_col[0];
}
