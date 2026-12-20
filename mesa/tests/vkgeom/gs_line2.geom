// gpu-win/mesa/tests/vkgeom/gs_line2.geom：静态形状，每个输入三角形输出 1 条水平线
//
// 输出两个顶点固定不变（静态形状）。线在输入三角形包围盒的竖直中线上，两端各内缩 25%。
// 1 像素宽的线的覆盖面按光栅化规则定，程序只判"线上有没有着色、旁边是清屏色"。
// 颜色在每个 EmitVertex 前重写一次：输出变量不会跨 EmitVertex 保留，写一次只有第一个顶点带上颜色。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O gs_line2.geom -o gs_line2.spv
//   python ../tools/spv2h.py gs_line2.spv gs_line2_spv.h gs_line2_spv
#version 450

layout(triangles) in;
layout(line_strip, max_vertices = 2) out;

layout(location = 0) in vec3 v_col[];
layout(location = 0) out vec3 g_col;

void main() {
   vec3 a = gl_in[0].gl_Position.xyz;
   vec3 b = gl_in[1].gl_Position.xyz;
   vec3 c = gl_in[2].gl_Position.xyz;
   vec2 mn = min(min(a.xy, b.xy), c.xy);
   vec2 mx = max(max(a.xy, b.xy), c.xy);
   float y = (mn.y + mx.y) * 0.5;
   float x0 = mn.x + (mx.x - mn.x) * 0.25;
   float x1 = mx.x - (mx.x - mn.x) * 0.25;
   gl_Position = vec4(x0, y, 0.0, 1.0);
   g_col = v_col[0];
   EmitVertex();
   gl_Position = vec4(x1, y, 0.0, 1.0);
   g_col = v_col[0];
   EmitVertex();
   EndPrimitive();
}
