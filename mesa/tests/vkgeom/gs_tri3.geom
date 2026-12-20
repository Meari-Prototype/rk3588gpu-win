// gpu-win/mesa/tests/vkgeom/gs_tri3.geom：静态形状，每个输入三角形输出 1 个三角形
//
// 输出三个顶点固定不变，可作为"静态形状"（输出顶点数编译期已知）的用例。
// 输出的三角形取输入三角形三条边的中点（中位三角形），位置完全由输入顶点决定。
// 颜色在每个 EmitVertex 前重写一次：输出变量不会跨 EmitVertex 保留，写一次只有第一个顶点带上颜色。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O gs_tri3.geom -o gs_tri3.spv
//   python ../tools/spv2h.py gs_tri3.spv gs_tri3_spv.h gs_tri3_spv
#version 450

layout(triangles) in;
layout(triangle_strip, max_vertices = 3) out;

layout(location = 0) in vec3 v_col[];
layout(location = 0) out vec3 g_col;

void main() {
   vec3 a = gl_in[0].gl_Position.xyz;
   vec3 b = gl_in[1].gl_Position.xyz;
   vec3 c = gl_in[2].gl_Position.xyz;
   gl_Position = vec4((a + b) * 0.5, 1.0);
   g_col = v_col[0];
   EmitVertex();
   gl_Position = vec4((b + c) * 0.5, 1.0);
   g_col = v_col[0];
   EmitVertex();
   gl_Position = vec4((c + a) * 0.5, 1.0);
   g_col = v_col[0];
   EmitVertex();
   EndPrimitive();
}
