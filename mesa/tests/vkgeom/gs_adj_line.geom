// gpu-win/mesa/tests/vkgeom/gs_adj_line.geom：带邻接的线段，输出围绕线段的矩形
//
// 输入带邻接：4 个顶点里真正属于线段的是 gl_in[1] 与 gl_in[2]，两端的邻接顶点只影响着色。
// 输出围绕该线段、半高 3 像素的矩形（画布 64 像素：3 像素 = 0.09375 NDC），便于逐像素判。
// 线列表与线条带两种拓扑都用这一段。
// 颜色在每个 EmitVertex 前重写一次：输出变量不会跨 EmitVertex 保留。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O gs_adj_line.geom -o gs_adj_line.spv
//   python ../tools/spv2h.py gs_adj_line.spv gs_adj_line_spv.h gs_adj_line_spv
#version 450

layout(lines_adjacency) in;
layout(triangle_strip, max_vertices = 4) out;

layout(location = 0) in vec3 v_col[];
layout(location = 0) out vec3 g_col;

void main() {
   vec2 p = gl_in[1].gl_Position.xy;
   vec2 q = gl_in[2].gl_Position.xy;
   const float h = 3.0 * 2.0 / 64.0;
   gl_Position = vec4(p.x, p.y - h, 0.0, 1.0);
   g_col = v_col[1];
   EmitVertex();
   gl_Position = vec4(q.x, q.y - h, 0.0, 1.0);
   g_col = v_col[1];
   EmitVertex();
   gl_Position = vec4(p.x, p.y + h, 0.0, 1.0);
   g_col = v_col[1];
   EmitVertex();
   gl_Position = vec4(q.x, q.y + h, 0.0, 1.0);
   g_col = v_col[1];
   EmitVertex();
   EndPrimitive();
}
