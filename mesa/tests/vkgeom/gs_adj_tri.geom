// gpu-win/mesa/tests/vkgeom/gs_adj_tri.geom：带邻接的三角形，输出真正的三角形
//
// 输入带邻接：6 个顶点里真正属于三角形的是 gl_in[0]、gl_in[2]、gl_in[4]，其余三个是邻接顶点。
// 程序按这三个顶点算期望区域：邻接顶点取错时画出的三角形与期望不符。
// 三角形列表与三角形条带两种拓扑都用这一段。
// 颜色在每个 EmitVertex 前重写一次：输出变量不会跨 EmitVertex 保留。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O gs_adj_tri.geom -o gs_adj_tri.spv
//   python ../tools/spv2h.py gs_adj_tri.spv gs_adj_tri_spv.h gs_adj_tri_spv
#version 450

layout(triangles_adjacency) in;
layout(triangle_strip, max_vertices = 3) out;

layout(location = 0) in vec3 v_col[];
layout(location = 0) out vec3 g_col;

void main() {
   gl_Position = vec4(gl_in[0].gl_Position.xyz, 1.0);
   g_col = v_col[0];
   EmitVertex();
   gl_Position = vec4(gl_in[2].gl_Position.xyz, 1.0);
   g_col = v_col[0];
   EmitVertex();
   gl_Position = vec4(gl_in[4].gl_Position.xyz, 1.0);
   g_col = v_col[0];
   EmitVertex();
   EndPrimitive();
}
