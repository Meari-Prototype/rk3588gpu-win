// gpu-win/mesa/tests/vkgeom/gs_inst_pt.geom：每个输入点输出 1 个方块
//
// 输入是点列表，输出是以点为中心、边长 12 像素的方块（画布 64 像素：6 像素 = 0.1875 NDC），
// 颜色取顶点段传来的那一个。实例号由顶点段决定点的位置，这一段不读实例号。
// 颜色在每个 EmitVertex 前重写一次：输出变量不会跨 EmitVertex 保留。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O gs_inst_pt.geom -o gs_inst_pt.spv
//   python ../tools/spv2h.py gs_inst_pt.spv gs_inst_pt_spv.h gs_inst_pt_spv
#version 450

layout(points) in;
layout(triangle_strip, max_vertices = 4) out;

layout(location = 0) in vec3 v_col[];
layout(location = 0) out vec3 g_col;

void main() {
   const float h = 0.1875;
   vec2 c = gl_in[0].gl_Position.xy;
   gl_Position = vec4(c.x - h, c.y - h, 0.0, 1.0);
   g_col = v_col[0];
   EmitVertex();
   gl_Position = vec4(c.x + h, c.y - h, 0.0, 1.0);
   g_col = v_col[0];
   EmitVertex();
   gl_Position = vec4(c.x - h, c.y + h, 0.0, 1.0);
   g_col = v_col[0];
   EmitVertex();
   gl_Position = vec4(c.x + h, c.y + h, 0.0, 1.0);
   g_col = v_col[0];
   EmitVertex();
   EndPrimitive();
}
