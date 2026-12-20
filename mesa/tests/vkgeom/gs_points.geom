// gpu-win/mesa/tests/vkgeom/gs_points.geom：每个输入三角形输出 1 个点
//
// 点写在输入三角形的重心，点大小写 8 像素（画布 64 像素：8 像素 = 0.25 NDC）。
// 程序按 8×8 方块逐像素判，点大小没生效时（按 1 像素画）会判不通过。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O gs_points.geom -o gs_points.spv
//   python ../tools/spv2h.py gs_points.spv gs_points_spv.h gs_points_spv
#version 450

layout(triangles) in;
layout(points, max_vertices = 1) out;

layout(location = 0) in vec3 v_col[];
layout(location = 0) out vec3 g_col;

void main() {
   vec2 c = (gl_in[0].gl_Position.xy + gl_in[1].gl_Position.xy + gl_in[2].gl_Position.xy) / 3.0;
   gl_PointSize = 8.0;
   gl_Position = vec4(c, 0.0, 1.0);
   g_col = v_col[0];
   EmitVertex();
   EndPrimitive();
}
