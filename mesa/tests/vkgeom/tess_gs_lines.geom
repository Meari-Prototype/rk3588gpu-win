// gpu-win/mesa/tests/vkgeom/tess_gs_lines.geom：vkgeom 细分接几何着色器用例的几何着色器（等值线域）
//
// 输入图元是线段：等值线域（isolines）的域着色器输出的就是线段，几何段按线段接收。
// 每条线段在自己的中点输出一个 6×6 像素的方块，颜色取域着色器给的 te_col。
// 级别 4 的等值线域有 4 条线、每条 4 段，共 16 条线段；中点落在 4 个列位置上，程序按列数判
// "细分把 16 条线段都交给了几何段"。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O tess_gs_lines.geom -o tess_gs_lines.spv
//   python ../tools/spv2h.py tess_gs_lines.spv tess_gs_lines_spv.h tess_gs_lines_spv
#version 450

layout(lines) in;
layout(triangle_strip, max_vertices = 4) out;

layout(location = 0) in vec3 te_col[];
layout(location = 0) out vec3 g_col;

void main() {
   vec3 c = (gl_in[0].gl_Position.xyz + gl_in[1].gl_Position.xyz) * 0.5;
   const float h = 3.0 / 32.0; /* 3 像素：方块边长 6 像素 */
   gl_Position = vec4(c.x - h, c.y - h, 0.0, 1.0);
   g_col = te_col[0];
   EmitVertex();
   gl_Position = vec4(c.x + h, c.y - h, 0.0, 1.0);
   g_col = te_col[0];
   EmitVertex();
   gl_Position = vec4(c.x - h, c.y + h, 0.0, 1.0);
   g_col = te_col[0];
   EmitVertex();
   gl_Position = vec4(c.x + h, c.y + h, 0.0, 1.0);
   g_col = te_col[0];
   EmitVertex();
   EndPrimitive();
}
