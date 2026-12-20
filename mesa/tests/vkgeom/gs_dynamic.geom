// gpu-win/mesa/tests/vkgeom/gs_dynamic.geom：动态形状，每个输入三角形输出 1～4 个顶点
//
// 输出的顶点数按图元号变（动态形状）：图元 0 发 1 个、1 发 2 个、2 发 3 个、3 发 4 个。
// 1 个与 2 个顶点构不成图元，画不出像素；3 个是三角形，4 个是矩形。形状取包围盒内缩 20%。
// 输入图元号用 gl_PrimitiveIDIn：几何段里 gl_PrimitiveID 是写给片元段的输出，不是输入（读它得未定值）。
// 颜色在每个 EmitVertex 前重写一次：输出变量不会跨 EmitVertex 保留。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O gs_dynamic.geom -o gs_dynamic.spv
//   python ../tools/spv2h.py gs_dynamic.spv gs_dynamic_spv.h gs_dynamic_spv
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
   vec2 d = (mx - mn) * 0.2;
   vec2 lo = mn + d;
   vec2 hi = mx - d;
   vec2 vt[4] = vec2[4](vec2(lo.x, lo.y), vec2(hi.x, lo.y), vec2(lo.x, hi.y), vec2(hi.x, hi.y));
   int n = gl_PrimitiveIDIn % 4 + 1;
   for (int i = 0; i < n; i++) {
      gl_Position = vec4(vt[i], 0.0, 1.0);
      g_col = v_col[0];
      EmitVertex();
   }
   EndPrimitive();
}
