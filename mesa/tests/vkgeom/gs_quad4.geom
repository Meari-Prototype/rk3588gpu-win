// gpu-win/mesa/tests/vkgeom/gs_quad4.geom：静态形状，每个输入三角形输出 1 个矩形
//
// 输出四个顶点固定不变（静态形状）。矩形取输入三角形包围盒内缩 25%，与轴对齐，便于逐像素判。
// 实例号由顶点段加进位置（见 geom_vs.vert），这一段只按输入顶点算，不用管实例。
// 颜色在每个 EmitVertex 前重写一次：输出变量不会跨 EmitVertex 保留，写一次只有第一个顶点带上颜色。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O gs_quad4.geom -o gs_quad4.spv
//   python ../tools/spv2h.py gs_quad4.spv gs_quad4_spv.h gs_quad4_spv
#version 450

layout(triangles) in;
layout(triangle_strip, max_vertices = 4) out;

layout(location = 0) in vec3 v_col[];
layout(location = 0) out vec3 g_col;

void main() {
   vec3 a = gl_in[0].gl_Position.xyz;
   vec3 b = gl_in[1].gl_Position.xyz;
   vec3 c = gl_in[2].gl_Position.xyz;
   vec2 mn = min(min(a.xy, b.xy), c.xy);
   vec2 mx = max(max(a.xy, b.xy), c.xy);
   vec2 d = (mx - mn) * 0.25;
   vec2 lo = mn + d;
   vec2 hi = mx - d;
   gl_Position = vec4(lo.x, lo.y, 0.0, 1.0);
   g_col = v_col[0];
   EmitVertex();
   gl_Position = vec4(hi.x, lo.y, 0.0, 1.0);
   g_col = v_col[0];
   EmitVertex();
   gl_Position = vec4(lo.x, hi.y, 0.0, 1.0);
   g_col = v_col[0];
   EmitVertex();
   gl_Position = vec4(hi.x, hi.y, 0.0, 1.0);
   g_col = v_col[0];
   EmitVertex();
   EndPrimitive();
}
