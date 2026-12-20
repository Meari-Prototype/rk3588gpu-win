// gpu-win/mesa/tests/vkgeom/rast_vp_gs.geom：多视口用例，几何段按图元号写视口号
//
// 输入是与 rast_vp_vs 相同的整幅三角形，输出原样 3 个顶点。视口号取输入图元号：程序画 4 个图元，
// 每个图元进一个视口，核对与顶点段写视口号的结果相同。
// gl_ViewportIndex 在每个 EmitVertex 之前重写一次：输出变量不跨 EmitVertex 保留。
// 编译（Vulkan SDK 1.4.363.0，SPIR-V 1.3）：
//   glslc --target-env=vulkan1.1 -O rast_vp_gs.geom -o rast_vp_gs.spv
//   python ../tools/spv2h.py rast_vp_gs.spv rast_vp_gs_spv.h rast_vp_gs_spv
#version 450

layout(triangles) in;
layout(triangle_strip, max_vertices = 3) out;

layout(location = 0) in vec3 v_col[];
layout(location = 0) out vec3 g_col;

void main() {
   for (int k = 0; k < 3; k++) {
      gl_ViewportIndex = gl_PrimitiveIDIn;
      gl_Position = gl_in[k].gl_Position;
      g_col = v_col[0];
      EmitVertex();
   }
   EndPrimitive();
}
