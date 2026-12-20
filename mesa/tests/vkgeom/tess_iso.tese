// gpu-win/mesa/tests/vkgeom/tess_iso.tese：vkgeom 细分组的等值线域着色器
//
// 四个控制点是两条线的端点：0、1 是第一段，2、3 是第二段。gl_TessCoord.x 沿线取点，
// .y 选线号。等距间隔，级别 4 的等值线域给出若干条横线，每条 5 个顶点。
// 本文件不带流输出装饰：等值线域的画面对比与接几何段两个用例都用它。
// 加流输出的用例用 tess_iso_xfb.tese（流输出装饰必须在管线的最后一个前置阶段上）。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O tess_iso.tese -o tess_iso.spv
//   python ../tools/spv2h.py tess_iso.spv tess_iso_spv.h tess_iso_spv
#version 450

layout(isolines, equal_spacing, ccw) in;

layout(location = 0) in vec3 tc_col[];
layout(location = 0) out vec3 te_col;

void main() {
   vec2 t = gl_TessCoord.xy;
   vec4 a = mix(gl_in[0].gl_Position, gl_in[1].gl_Position, t.x);
   vec4 b = mix(gl_in[2].gl_Position, gl_in[3].gl_Position, t.x);
   gl_Position = mix(a, b, t.y);
   te_col = tc_col[0];
}
