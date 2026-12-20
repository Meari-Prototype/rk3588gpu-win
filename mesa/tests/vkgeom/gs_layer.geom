// gpu-win/mesa/tests/vkgeom/gs_layer.geom：每个输入三角形输出 1 个三角形，并按图元号写层号
//
// 输出取输入三角形包围盒内缩 25% 的右下半个三角形（3 个顶点，1 个图元）。
// gl_Layer 取输入图元号，程序用 4 层的帧缓冲核对：第 i 层应当只有第 i 个图元的三角形。
// 每次只发一个图元：一条条带里的第二个三角形取哪个顶点的层号，规范没说死，多个图元一个层号更清楚。
// 层号用 gl_PrimitiveIDIn：几何段里 gl_PrimitiveID 是写给片元段的输出，不是输入。
// 颜色在每个 EmitVertex 前重写一次：输出变量不会跨 EmitVertex 保留。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O gs_layer.geom -o gs_layer.spv
//   python ../tools/spv2h.py gs_layer.spv gs_layer_spv.h gs_layer_spv
#version 450

layout(triangles) in;
layout(triangle_strip, max_vertices = 3) out;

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
   gl_Layer = gl_PrimitiveIDIn;
   gl_Position = vec4(lo.x, lo.y, 0.0, 1.0);
   g_col = v_col[0];
   EmitVertex();
   gl_Position = vec4(hi.x, lo.y, 0.0, 1.0);
   g_col = v_col[0];
   EmitVertex();
   gl_Position = vec4(hi.x, hi.y, 0.0, 1.0);
   g_col = v_col[0];
   EmitVertex();
   EndPrimitive();
}
