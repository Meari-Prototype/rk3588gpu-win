// gpu-win/mesa/tests/vkgeom/tess_gs.geom：vkgeom 细分接几何着色器用例的几何着色器
//
// 输入图元是三角形：细分（三角形域）的输出图元就是三角形，几何段按三角形接收。
// 每个输入三角形在自己的重心位置输出一个 6x6 像素的方块，颜色取域着色器给的 te_col。
// 级别 1 时整个补丁就是一个三角形，重心是补丁重心 (32,24)，程序判那里正好一个 6x6 方块。
// 级别更高时内部三角形的划分与顶点次序由实现定，重心不好算，所以用例不用更高的级别。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O tess_gs.geom -o tess_gs.spv
//   python ../tools/spv2h.py tess_gs.spv tess_gs_spv.h tess_gs_spv
#version 450

layout(triangles) in;
layout(triangle_strip, max_vertices = 4) out;

layout(location = 0) in vec3 te_col[];
layout(location = 0) out vec3 g_col;

void main() {
   vec3 c = (gl_in[0].gl_Position.xyz + gl_in[1].gl_Position.xyz + gl_in[2].gl_Position.xyz) / 3.0;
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
